#!/usr/bin/env python3
"""Unified linked builder, auto-sync watcher & MODHUB_BUNDLE_v1 single-file packager for ModHub.

Usage:
  python tools/build.py                      # Sync versions -> smart rebuild changed DLLs/stub -> pack dist/ModHub.exe
  python tools/build.py --rebuild-mods       # Force recompile all linked mod DLLs before packing
  python tools/build.py --rebuild-stub       # Force recompile ModHub_stub.exe before packing
  python tools/build.py --use-existing-dlls  # Reuse current built mod DLLs without recompiling them
  python tools/build.py --auto-snapshot      # Automatically save a ModHub snapshot if bundle contents changed
  python tools/build.py --watch              # Watch all linked game repos & ModHub src and auto-sync on any change
  python tools/build.py --verify-only        # Verify dist/ModHub.exe bundle integrity against source DLLs
  python tools/build.py --check-fresh        # Strict zero-drift gate: src, DLLs, CHANGELOG versions, games.json & bundle
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAMES_JSON = os.path.join(ROOT, "games.json")
SRC_DIR = os.path.join(ROOT, "src")
ASSETS_DIR = os.path.join(ROOT, "assets")
BUILD_DIR = os.path.join(ROOT, "build")
DIST_DIR = os.path.join(ROOT, "dist")
STUB_EXE = os.path.join(BUILD_DIR, "ModHub_stub.exe")
RES_OBJ = os.path.join(BUILD_DIR, "modhub_res.o")
RC_FILE = os.path.join(SRC_DIR, "modhub.rc")
OUT_EXE = os.path.join(DIST_DIR, "ModHub.exe")
SNAPSHOT_PY = os.path.join(ROOT, "tools", "snapshot.py")
BUNDLE_MAGIC = b"MODHUB_BUNDLE_v1"

RUNTIME_KEYS = (
    "id", "name_sc", "name_tc", "name_en",
    "modName", "version", "engine", "exeName",
    "windowClass", "overlayClass", "aliveMutex", "unloadEvent",
    "configSubdir", "launchArgs", "repoUrl",
    "tags_sc", "tags_tc", "tags_en", "dllFile",
)


def find_gpp():
    candidates = [
        r"D:\Program Files\mingw64\bin\g++.exe",
        shutil.which("g++") or "",
    ]
    for c in candidates:
        if c and os.path.isfile(c):
            return c
    raise RuntimeError("MinGW-w64 g++ not found. Checked D:\\Program Files\\mingw64\\bin\\g++.exe and PATH.")


def find_windres(gpp: str):
    candidates = [
        os.path.join(os.path.dirname(gpp), "windres.exe"),
        shutil.which("windres") or "",
    ]
    for c in candidates:
        if c and os.path.isfile(c):
            return c
    raise RuntimeError("MinGW-w64 windres.exe not found next to g++ or in PATH.")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


STATIC_RUNTIME_DLLS = ("libwinpthread-1.dll", "libgcc_s_seh-1.dll", "libstdc++-6.dll")


def pe_imports(path: str):
    """Return the PE import DLL names, parsed without external tools."""
    with open(path, "rb") as fh:
        data = fh.read()
    if len(data) < 0x40 or data[:2] != b"MZ":
        raise RuntimeError(f"Not a PE file: {path}")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        raise RuntimeError(f"Bad PE header: {path}")
    machine, nsections = struct.unpack_from("<HH", data, pe + 4)
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic == 0x20B:
        dd_off = opt + 112
    elif magic == 0x10B:
        dd_off = opt + 96
    else:
        raise RuntimeError(f"Unknown PE optional-header magic in {path}: {magic:#x}")
    imp_rva, _imp_size = struct.unpack_from("<II", data, dd_off + 8)
    if not imp_rva:
        return []
    sec_off = opt + opt_size
    sections = []
    for i in range(nsections):
        off = sec_off + i * 40
        vsize, va, raw_size, raw_ptr = struct.unpack_from("<IIII", data, off + 8)
        sections.append((va, max(vsize, raw_size), raw_ptr))

    def rva_to_off(rva: int) -> int:
        for va, size, raw_ptr in sections:
            if va <= rva < va + size:
                return rva - va + raw_ptr
        raise RuntimeError(f"RVA {rva:#x} outside sections in {path}")

    def read_cstr(off: int) -> str:
        end = data.find(b"\0", off)
        if end < 0:
            raise RuntimeError(f"Unterminated import name in {path}")
        return data[off:end].decode("ascii", "replace")

    names = []
    desc = rva_to_off(imp_rva)
    while desc + 20 <= len(data):
        orig_first, _ts, _fc, name_rva, first_thunk = struct.unpack_from("<IIIII", data, desc)
        if not orig_first and not name_rva and not first_thunk:
            break
        names.append(read_cstr(rva_to_off(name_rva)))
        desc += 20
    return names


def assert_static_runtime(path: str):
    bad = [n for n in pe_imports(path) if n.lower() in STATIC_RUNTIME_DLLS]
    if bad:
        raise RuntimeError(f"Dynamic C/C++ runtime still imported by {path}: {', '.join(sorted(set(bad)))}")
    print(f"[static-check] OK  {os.path.basename(path)} imports only system DLLs ({len(pe_imports(path))} imports)")


def newest_mtime(paths) -> float:
    latest = 0.0
    for p in paths:
        if os.path.isfile(p):
            latest = max(latest, os.path.getmtime(p))
        elif os.path.isdir(p):
            for dp, _, fns in os.walk(p):
                for fn in fns:
                    if fn.endswith((".h", ".hpp", ".c", ".cpp", ".rc", ".ico")):
                        latest = max(latest, os.path.getmtime(os.path.join(dp, fn)))
    return latest


def run_cmd(cmd, cwd):
    t0 = time.time()
    proc = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    dt = time.time() - t0
    if proc.stdout.strip():
        print(proc.stdout.strip())
    if proc.stderr.strip():
        print(proc.stderr.strip(), file=sys.stderr)
    if proc.returncode != 0:
        raise RuntimeError(f"Command failed (rc={proc.returncode}) in {cwd}: {' '.join(cmd)}")
    return dt, proc.stderr.strip()


def detect_changelog_version(source_dir: str):
    cl_path = os.path.join(source_dir, "CHANGELOG.md")
    if not os.path.isfile(cl_path):
        return None
    try:
        with open(cl_path, "r", encoding="utf-8", errors="ignore") as fh:
            for line in fh:
                s = line.strip()
                if not s.startswith("## "):
                    continue
                m_ver = re.search(r"v\d+\.\d+(?:\.\d+)?", s)
                if not m_ver:
                    continue
                ver = m_ver.group(0)
                m_cl = re.search(r"CL-\d+", s)
                if m_cl:
                    return f"{ver} ({m_cl.group(0)})"
                return ver
    except OSError:
        return None
    return None


def sync_versions_from_changelogs(cfg: dict) -> bool:
    changed = False
    for g in cfg["games"]:
        src_dir = os.path.normpath(os.path.join(ROOT, g["sourceDir"]))
        detected = detect_changelog_version(src_dir)
        if detected and detected != g.get("version"):
            print(f"[sync-ver] {g['id']}: {g.get('version')} -> {detected}")
            g["version"] = detected
            changed = True
    if changed:
        with open(GAMES_JSON, "w", encoding="utf-8") as fh:
            json.dump(cfg, fh, ensure_ascii=False, indent=2)
            fh.write("\n")
    return changed


def read_existing_bundle_fingerprint():
    """Return a stable fingerprint of embedded payloads + versions + stub size/hash (ignoring builtAt)."""
    if not os.path.isfile(OUT_EXE):
        return None
    try:
        with open(OUT_EXE, "rb") as fh:
            blob = fh.read()
        if len(blob) < 32:
            return None
        magic, manifest_off, manifest_size, _ = struct.unpack("<16sQII", blob[-32:])
        if magic != BUNDLE_MAGIC:
            return None
        manifest = json.loads(blob[manifest_off:manifest_off + manifest_size].decode("utf-8"))
        games = manifest.get("games", [])
        stub_end = games[0]["payloadOffset"] if games else manifest_off
        stub_sha = sha256_bytes(blob[:stub_end])
        return (
            manifest.get("hubVersion", ""),
            stub_sha,
            tuple((g.get("id"), g.get("version"), g.get("sha256"), g.get("payloadSize")) for g in games),
        )
    except Exception:
        return None


def ensure_mod_dll(gpp: str, game: dict, force_rebuild: bool, reuse_only: bool) -> str:
    dll_path = os.path.normpath(os.path.join(ROOT, game["dllPath"]))
    src_dir = os.path.normpath(os.path.join(ROOT, game["sourceDir"]))
    watch_paths = [os.path.normpath(os.path.join(ROOT, p)) for p in game.get("watchPaths", [])]

    need_build = False
    reason = ""
    if reuse_only and os.path.isfile(dll_path):
        assert_static_runtime(dll_path)
    if not os.path.isfile(dll_path):
        need_build = True
        reason = "DLL missing"
    elif force_rebuild:
        need_build = True
        reason = "--rebuild-mods"
    elif not reuse_only and watch_paths:
        src_t = newest_mtime(watch_paths)
        dll_t = os.path.getmtime(dll_path)
        if src_t > dll_t + 0.5:
            need_build = True
            reason = "source newer than DLL"
    elif not reuse_only:
        try:
            assert_static_runtime(dll_path)
        except RuntimeError:
            need_build = True
            reason = "dynamic C/C++ runtime import detected"

    if need_build:
        if reuse_only and not os.path.isfile(dll_path):
            raise RuntimeError(f"Missing DLL for {game['id']}: {dll_path}")
        if not reuse_only:
            os.makedirs(os.path.dirname(dll_path), exist_ok=True)
            cmd = [gpp] + list(game["buildArgs"])
            print(f"[build-mod] {game['id']} ({reason})...")
            dt, warn = run_cmd(cmd, src_dir)
            if warn:
                print(f"[warn] {game['id']} compiler output above")
            print(f"[build-mod] {game['id']} -> {dll_path} ({os.path.getsize(dll_path):,} B, {dt:.2f}s)")
    else:
        print(f"[reuse-mod] {game['id']} -> {dll_path} ({os.path.getsize(dll_path):,} B)")

    if not os.path.isfile(dll_path):
        raise RuntimeError(f"DLL still missing after build: {dll_path}")
    assert_static_runtime(dll_path)
    return dll_path


def ensure_stub(gpp: str, force_rebuild: bool):
    os.makedirs(BUILD_DIR, exist_ok=True)
    need_build = force_rebuild or not os.path.isfile(STUB_EXE)
    reason = "--rebuild-stub" if force_rebuild else "stub missing"
    if not need_build:
        src_t = newest_mtime([SRC_DIR, ASSETS_DIR])
        stub_t = os.path.getmtime(STUB_EXE)
        if src_t > stub_t + 0.5:
            need_build = True
            reason = "ModHub src/assets newer than stub"
    if not need_build:
        try:
            assert_static_runtime(STUB_EXE)
        except RuntimeError:
            need_build = True
            reason = "dynamic C/C++ runtime import detected"

    if not need_build:
        print(f"[reuse-hub] ModHub_stub.exe ({os.path.getsize(STUB_EXE):,} B)")
        return

    extra_objs = []
    if os.path.isfile(RC_FILE):
        windres = find_windres(gpp)
        mingw_bin = os.path.dirname(gpp)
        if mingw_bin and mingw_bin not in os.environ.get("PATH", ""):
            os.environ["PATH"] = mingw_bin + os.pathsep + os.environ.get("PATH", "")
        res_cmd = [
            windres, "--use-temp-file",
            "--preprocessor=gcc",
            "--preprocessor-arg=-E", "--preprocessor-arg=-xc", "--preprocessor-arg=-DRC_INVOKED",
            "-I", ROOT, "-O", "coff", RC_FILE, "-o", RES_OBJ,
        ]
        print("[build-hub] Compiling icon resource (src/modhub.rc)...")
        run_cmd(res_cmd, ROOT)
        extra_objs.append(RES_OBJ)

    cmd = [
        gpp,
        "-std=c++17", "-O2", "-Wall", "-Wextra",
        "-mwindows", "-municode",
        "-o", STUB_EXE,
        os.path.join(SRC_DIR, "main.cpp"),
    ] + extra_objs + [
        "-lgdiplus", "-lgdi32", "-luser32", "-lole32",
        "-lcomdlg32", "-lshell32", "-ladvapi32", "-lwinhttp",
        "-static",
    ]
    print(f"[build-hub] Compiling ModHub_stub.exe ({reason}, -Wall -Wextra)...")
    dt, warn = run_cmd(cmd, ROOT)
    if warn:
        raise RuntimeError("ModHub_stub.exe compiled with warnings; please fix to keep zero-warning build.")
    print(f"[build-hub] ModHub_stub.exe ({os.path.getsize(STUB_EXE):,} B, {dt:.2f}s)")
    assert_static_runtime(STUB_EXE)


def ensure_medium_integrity(path: str):
    """A file created inside a Low-labeled workspace inherits a Low mandatory label.
    Explorer then starts it at Low integrity, where writes to %TEMP%/%LOCALAPPDATA%
    fail with ERROR_ACCESS_DENIED. Raise the finished EXE back to Medium."""
    try:
        res = subprocess.run(["icacls", path, "/setintegritylevel", "Medium"],
                             cwd=ROOT, capture_output=True, text=True, timeout=30)
        if res.returncode != 0:
            print(f"[pack][warn] could not set Medium integrity label: {res.stderr.strip() or res.stdout.strip()}",
                  file=sys.stderr)
        else:
            print(f"[pack] integrity label: Medium ({os.path.basename(path)})")
    except Exception as exc:
        print(f"[pack][warn] could not set Medium integrity label: {exc}", file=sys.stderr)


def pack_bundle(cfg: dict, dll_map: dict):
    os.makedirs(DIST_DIR, exist_ok=True)
    with open(STUB_EXE, "rb") as fh:
        stub_bytes = fh.read()

    out = bytearray(stub_bytes)
    manifest_games = []

    for g in cfg["games"]:
        dll_path = dll_map[g["id"]]
        with open(dll_path, "rb") as fh:
            dll_bytes = fh.read()
        offset = len(out)
        out.extend(dll_bytes)

        entry = {k: g.get(k, "") for k in RUNTIME_KEYS}
        entry["payloadOffset"] = offset
        entry["payloadSize"] = len(dll_bytes)
        entry["sha256"] = sha256_bytes(dll_bytes)
        manifest_games.append(entry)

    manifest = {
        "hubName": cfg.get("hubName", "ModHub"),
        "hubVersion": cfg.get("hubVersion", "1.0.0"),
        "updateRepo": cfg.get("updateRepo", "cxk-web/modhub"),
        "updateAsset": cfg.get("updateAsset", "ModHub.exe"),
        "builtAt": time.strftime("%Y-%m-%d %H:%M:%S"),
        "games": manifest_games,
    }
    manifest_bytes = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    manifest_off = len(out)
    out.extend(manifest_bytes)
    footer = struct.pack("<16sQII", BUNDLE_MAGIC, manifest_off, len(manifest_bytes), len(manifest_games))
    out.extend(footer)

    with open(OUT_EXE, "wb") as fh:
        fh.write(out)
    ensure_medium_integrity(OUT_EXE)

    print(f"[pack] Output: {OUT_EXE} ({len(out):,} B) | stub={len(stub_bytes):,} B | manifest={len(manifest_bytes):,} B")


def verify_bundle(cfg: dict, dll_map: dict):
    if not os.path.isfile(OUT_EXE):
        raise RuntimeError(f"Bundle not found: {OUT_EXE}")
    with open(OUT_EXE, "rb") as fh:
        blob = fh.read()
    assert_static_runtime(OUT_EXE)
    if len(blob) < 32:
        raise RuntimeError("Bundle too small")
    magic, manifest_off, manifest_size, entry_count = struct.unpack("<16sQII", blob[-32:])
    if magic != BUNDLE_MAGIC:
        raise RuntimeError(f"Bad bundle magic: {magic!r}")
    manifest = json.loads(blob[manifest_off:manifest_off + manifest_size].decode("utf-8"))
    games = manifest.get("games", [])
    if len(games) != entry_count or len(games) != len(cfg["games"]):
        raise RuntimeError(f"Entry count mismatch: footer={entry_count}, manifest={len(games)}")

    for g in games:
        off = g["payloadOffset"]
        sz = g["payloadSize"]
        extracted = blob[off:off + sz]
        got_sha = sha256_bytes(extracted)
        exp_sha = sha256_file(dll_map[g["id"]])
        if got_sha != g["sha256"] or got_sha != exp_sha:
            raise RuntimeError(f"SHA-256 mismatch for {g['id']}: got={got_sha}, exp={exp_sha}")
        print(f"[verify] OK  {g['id']:<12} {g['version']:<18} {sz:>10,} B  sha256={got_sha[:16]}")
    print(f"[verify] ALL PASSED ({len(games)} payloads verified in {OUT_EXE})")


def check_fresh(cfg: dict) -> int:
    """Strict zero-drift check across src mtimes, DLLs, CHANGELOG versions, games.json, stub & dist/ModHub.exe."""
    issues = []

    if not os.path.isfile(STUB_EXE):
        issues.append(f"stub missing: {STUB_EXE}")
    else:
        try:
            assert_static_runtime(STUB_EXE)
        except RuntimeError as exc:
            issues.append(str(exc))
        src_t = newest_mtime([SRC_DIR, ASSETS_DIR])
        stub_t = os.path.getmtime(STUB_EXE)
        if src_t > stub_t + 0.5:
            issues.append("ModHub src/assets is newer than build/ModHub_stub.exe")

    if not os.path.isfile(OUT_EXE):
        issues.append(f"bundle missing: {OUT_EXE}")
        for x in issues:
            print(f"[STALE] {x}", file=sys.stderr)
        return 1

    with open(OUT_EXE, "rb") as fh:
        blob = fh.read()
    if len(blob) < 32:
        issues.append("dist/ModHub.exe is truncated (<32 B)")
    else:
        try:
            assert_static_runtime(OUT_EXE)
        except RuntimeError as exc:
            issues.append(str(exc))
        magic, manifest_off, manifest_size, entry_count = struct.unpack("<16sQII", blob[-32:])
        if magic != BUNDLE_MAGIC:
            issues.append(f"bad bundle magic: {magic!r}")
        else:
            manifest = json.loads(blob[manifest_off:manifest_off + manifest_size].decode("utf-8"))
            mgames = manifest.get("games", [])
            if manifest.get("hubVersion") != cfg.get("hubVersion"):
                issues.append(f"hubVersion drift: games.json={cfg.get('hubVersion')} vs bundle={manifest.get('hubVersion')}")
            if entry_count != len(mgames) or len(mgames) != len(cfg["games"]):
                issues.append(f"game count drift: games.json={len(cfg['games'])} vs bundle={len(mgames)}")

            stub_end = mgames[0]["payloadOffset"] if mgames else manifest_off
            if os.path.isfile(STUB_EXE):
                emb_stub_sha = sha256_bytes(blob[:stub_end])
                disk_stub_sha = sha256_file(STUB_EXE)
                if emb_stub_sha != disk_stub_sha:
                    issues.append(f"embedded stub drift: bundle={emb_stub_sha[:12]} vs disk={disk_stub_sha[:12]}")

            m_by_id = {m.get("id"): m for m in mgames}
            for g in cfg["games"]:
                gid = g["id"]
                src_dir = os.path.normpath(os.path.join(ROOT, g["sourceDir"]))
                dll_path = os.path.normpath(os.path.join(ROOT, g["dllPath"]))
                watch_paths = [os.path.normpath(os.path.join(ROOT, p)) for p in g.get("watchPaths", [])]

                if not os.path.isfile(dll_path):
                    issues.append(f"{gid}: DLL missing ({dll_path})")
                    continue
                try:
                    assert_static_runtime(dll_path)
                except RuntimeError as exc:
                    issues.append(str(exc))

                if watch_paths:
                    st_src = newest_mtime(watch_paths)
                    st_dll = os.path.getmtime(dll_path)
                    if st_src > st_dll + 0.5:
                        issues.append(f"{gid}: source files newer than {os.path.basename(dll_path)}")

                cl_ver = detect_changelog_version(src_dir)
                json_ver = g.get("version", "")
                if cl_ver and cl_ver != json_ver:
                    issues.append(f"{gid}: CHANGELOG ({cl_ver}) != games.json ({json_ver})")

                m = m_by_id.get(gid)
                if not m:
                    issues.append(f"{gid}: missing from dist/ModHub.exe manifest")
                    continue

                for rk in RUNTIME_KEYS:
                    if str(g.get(rk, "")) != str(m.get(rk, "")):
                        issues.append(f"{gid}: metadata '{rk}' drift (games.json={g.get(rk)!r} vs bundle={m.get(rk)!r})")

                off = m.get("payloadOffset", 0)
                sz = m.get("payloadSize", 0)
                emb_sha = sha256_bytes(blob[off:off + sz])
                disk_sha = sha256_file(dll_path)
                if emb_sha != m.get("sha256") or emb_sha != disk_sha:
                    issues.append(f"{gid}: DLL SHA-256 drift (bundle={emb_sha[:12]} vs disk={disk_sha[:12]})")
                else:
                    print(f"[fresh] OK  {gid:<12} {json_ver:<18} {sz:>10,} B  sha256={emb_sha[:16]}")

    if issues:
        for x in issues:
            print(f"[STALE] {x}", file=sys.stderr)
        print(f"[fresh] FAILED ({len(issues)} drift issue(s) found) — run: python tools\\build.py --auto-snapshot", file=sys.stderr)
        return 1

    print(f"[fresh] ALL FRESH (zero drift across src, DLLs, CHANGELOG versions, games.json & {OUT_EXE})")
    return 0


def build_once(args):
    with open(GAMES_JSON, "r", encoding="utf-8") as fh:
        cfg = json.load(fh)

    if args.verify_only:
        dll_map = {g["id"]: os.path.normpath(os.path.join(ROOT, g["dllPath"])) for g in cfg["games"]}
        verify_bundle(cfg, dll_map)
        return

    before_fp = read_existing_bundle_fingerprint()
    sync_versions_from_changelogs(cfg)

    gpp = find_gpp()
    dll_map = {}
    for g in cfg["games"]:
        dll_map[g["id"]] = ensure_mod_dll(gpp, g, args.rebuild_mods, args.use_existing_dlls)

    ensure_stub(gpp, args.rebuild_stub)

    # Compute target fingerprint before rewriting dist/ModHub.exe
    stub_sha = sha256_file(STUB_EXE)
    target_fp = (
        cfg.get("hubVersion", "1.0.0"),
        stub_sha,
        tuple((g["id"], g.get("version", ""), sha256_file(dll_map[g["id"]]), os.path.getsize(dll_map[g["id"]])) for g in cfg["games"]),
    )
    changed = (before_fp != target_fp)

    pack_bundle(cfg, dll_map)
    verify_bundle(cfg, dll_map)

    if args.auto_snapshot and changed and os.path.isfile(SNAPSHOT_PY):
        ver_summary = ", ".join(f"{g['id']}={g.get('version')}" for g in cfg["games"])
        note = f"auto-sync: {ver_summary}"
        subprocess.run([sys.executable, SNAPSHOT_PY, "-m", note], cwd=ROOT, check=False)
    elif args.auto_snapshot and not changed:
        print("[snapshot] Skipped (bundle contents unchanged)")


def scan_watch_fingerprint():
    with open(GAMES_JSON, "r", encoding="utf-8") as fh:
        cfg = json.load(fh)
    files = [GAMES_JSON]
    for dp, _, fns in os.walk(SRC_DIR):
        for fn in fns:
            if fn.endswith((".h", ".hpp", ".c", ".cpp")):
                files.append(os.path.join(dp, fn))
    for g in cfg["games"]:
        src_dir = os.path.normpath(os.path.join(ROOT, g["sourceDir"]))
        cl = os.path.join(src_dir, "CHANGELOG.md")
        if os.path.isfile(cl):
            files.append(cl)
        dll = os.path.normpath(os.path.join(ROOT, g["dllPath"]))
        if os.path.isfile(dll):
            files.append(dll)
        for wp in g.get("watchPaths", []):
            full = os.path.normpath(os.path.join(ROOT, wp))
            if os.path.isfile(full):
                files.append(full)
            elif os.path.isdir(full):
                for dp, _, fns in os.walk(full):
                    for fn in fns:
                        if fn.endswith((".h", ".hpp", ".c", ".cpp")):
                            files.append(os.path.join(dp, fn))
    snap = {}
    for p in sorted(set(files)):
        try:
            st = os.stat(p)
            snap[p] = (int(st.st_mtime_ns), st.st_size)
        except OSError:
            pass
    return snap


def watch_loop(args):
    print("[watch] Monitoring ModHub src, games.json, and all linked game repos (Ctrl+C to stop)...")
    build_once(args)
    prev = scan_watch_fingerprint()
    try:
        while True:
            time.sleep(1.5)
            cur = scan_watch_fingerprint()
            if cur != prev:
                changed = [os.path.basename(k) for k in set(cur) | set(prev) if cur.get(k) != prev.get(k)]
                print(f"\n[watch] Detected update ({', '.join(changed[:5])}), syncing ModHub...")
                time.sleep(0.5)  # brief debounce for multi-file saves
                try:
                    build_once(args)
                except Exception as exc:
                    print(f"[watch][error] {exc}", file=sys.stderr)
                prev = scan_watch_fingerprint()
    except KeyboardInterrupt:
        print("\n[watch] Stopped.")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rebuild-mods", action="store_true", help="Force recompile all linked mod DLLs")
    ap.add_argument("--rebuild-stub", action="store_true", help="Force recompile ModHub_stub.exe")
    ap.add_argument("--use-existing-dlls", action="store_true", help="Do not recompile linked mod DLLs")
    ap.add_argument("--auto-snapshot", action="store_true", help="Save a snapshot when bundle contents change")
    ap.add_argument("--watch", action="store_true", help="Watch files and automatically resync ModHub.exe on edits")
    ap.add_argument("--verify-only", action="store_true", help="Only verify existing dist/ModHub.exe")
    ap.add_argument("--check-fresh", action="store_true", help="Fail non-zero if any src/DLL/CHANGELOG/games.json/bundle drift exists")
    args = ap.parse_args()

    if args.check_fresh:
        with open(GAMES_JSON, "r", encoding="utf-8") as fh:
            cfg = json.load(fh)
        return check_fresh(cfg)

    if args.watch:
        watch_loop(args)
    else:
        build_once(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
