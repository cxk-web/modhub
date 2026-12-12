#!/usr/bin/env python3
"""Snapshot / rollback helper for ModHub."""
import argparse
import hashlib
import os
import shutil
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BACKUPS = os.path.join(ROOT, "backups")

FILES = [
    r"games.json",
    r"src\hub_types.h",
    r"src\hub_bundle.h",
    r"src\hub_config.h",
    r"src\hub_injector.h",
    r"src\hub_ui.h",
    r"src\main.cpp",
    r"tools\build.py",
    r"build\ModHub_stub.exe",
    r"dist\ModHub.exe",
]


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()[:16]


def snapshot(msg):
    os.makedirs(BACKUPS, exist_ok=True)
    sid = time.strftime("%Y%m%d_%H%M%S")
    dest = os.path.join(BACKUPS, sid)
    n = 2
    while os.path.exists(dest):
        sid = "%s_%d" % (time.strftime("%Y%m%d_%H%M%S"), n)
        dest = os.path.join(BACKUPS, sid)
        n += 1
    os.makedirs(dest, exist_ok=False)
    lines = ["id: %s" % sid, "when: %s" % time.strftime("%Y-%m-%d %H:%M:%S"), "note: %s" % (msg or "")]
    copied = 0
    for rel in FILES:
        src = os.path.join(ROOT, rel)
        if not os.path.isfile(src):
            lines.append("missing: %s" % rel)
            continue
        out = os.path.join(dest, rel.replace("\\", "_"))
        shutil.copy2(src, out)
        lines.append("%-28s %10d  sha=%s" % (rel, os.path.getsize(src), sha(src)))
        copied += 1
    with open(os.path.join(dest, "meta.txt"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")
    print("[snapshot] %s (%d files) -> %s" % (sid, copied, dest))
    for l in lines[3:]:
        print("   " + l)
    return sid


def list_snaps():
    if not os.path.isdir(BACKUPS):
        print("no snapshots yet")
        return []
    ids = sorted(d for d in os.listdir(BACKUPS) if os.path.isdir(os.path.join(BACKUPS, d)))
    for sid in ids:
        meta = os.path.join(BACKUPS, sid, "meta.txt")
        note = ""
        if os.path.isfile(meta):
            for line in open(meta, encoding="utf-8"):
                if line.startswith("note: "):
                    note = line[6:].strip()
        print("%s  %s" % (sid, note))
    return ids


def restore(prefix):
    ids = list_snaps()
    match = [i for i in ids if i == prefix] or [i for i in ids if i.startswith(prefix)]
    if not match:
        print("[!] no snapshot matching %r" % prefix)
        return 1
    sid = match[-1]
    dest = os.path.join(BACKUPS, sid)
    print("[restore] %s" % sid)
    for rel in FILES:
        src = os.path.join(dest, rel.replace("\\", "_"))
        if not os.path.isfile(src):
            continue
        target = os.path.join(ROOT, rel)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy2(src, target)
        print("  restored %-28s sha=%s" % (rel, sha(target)))
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-m", "--message", default="")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--restore", default="")
    ap.add_argument("--restore-last", action="store_true")
    a = ap.parse_args()
    if a.list:
        list_snaps()
        return 0
    if a.restore:
        return restore(a.restore)
    if a.restore_last:
        ids = list_snaps()
        return restore(ids[-2] if len(ids) > 1 else ids[-1]) if ids else 1
    snapshot(a.message)
    return 0


if __name__ == "__main__":
    sys.exit(main())
