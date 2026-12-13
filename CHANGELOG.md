# Changelog — ModHub

## [v1.2.0] - 2026-12-13 — 同步内置 MortuusMod v3.6.1 与 DeadSectorMod v1.6.0
- **内置 MortuusMod 升级至 `v3.6.1`**：7 大类 × 4 子页导航升级，新增分类世界透视（神秘箱/电闸/特长机/升级台/场上 Buff/彩蛋道具/墙枪/贩卖机）、两步安全传送 + 3 坐标书签 + 远程交互、一键全图修窗与直通 Mother Boss 战、机动强化（原生空中冲刺/多段跳/全跑酷解锁/跳跃重力）、强改全自动/奇迹武器/近战技能零冷却、7 种主动 Buff 生成与一键吸附、双模式黑洞吸怪（同帧模型/ESP 对齐）与无闪退僵尸隐身，房主分级防护同步扩展。
- **内置 DeadSectorMod 升级至 `v1.6.0 (CL-16282)`**：升级四套独立 ESP/骨架/视线、弹道自瞄/子追、传送书签/闪现、吸怪/子弹时间、33 升级/45 枪械与队友支援。
- **保持内置 DeadZoneMod `v1.0.5`** 并通过 `tools/build.py --check-fresh` 全量零漂移与 SHA-256 双向校验。

## [v1.1.0] - 2026-12-12 — 内置版本检查与软件内自动更新
- **启动自动版本检查与一键内更新**：新增 `src/hub_updater.h`（基于 Windows 原生 `WinHTTP`，零第三方依赖），启动时后台自动查询 GitHub Releases 最新版本；检测到新版本时弹窗提示更新日志并支持确认后一键下载、完整校验、覆盖原文件并无缝重启。
- **直连优先 + 国内镜像自动回退**：API 查询与 `.exe` 资产下载均优先直连 GitHub，失败时自动依次尝试 `ghfast.top`、`gh-proxy.com`、`mirror.ghproxy.com` 加速镜像；下载后强制校验 PE 头 (`MZ`) + `MODHUB_BUNDLE_v1` 尾部校验与内嵌 Manifest，防止镜像异常页面污染原文件。
- **原始路径追踪 (`--origin`) 与单实例无缝交接**：`%TEMP%\ModHub` 沙箱重执行与 UAC 提权时自动透传 `--origin`，确保更新精确覆盖用户原始 `ModHub.exe`，重启前自动释放单实例互斥锁。
- **顶部标题栏状态胶囊 & CLI 支持**：标题栏新增实时更新胶囊（`检查更新` / `已是最新 ✓` / `更新 vX.Y.Z ↑` / `下载中 XX%`），并新增 `--check-update` 命令行检查入口；`games.json` 新增 `updateRepo` / `updateAsset` 配置项。

## [v1.0.1] - 2026-12-07 — 全自动同步闭环与实时监听
- **自动版本同步与增量封包**：`tools/build.py` 自动从各子项目 `CHANGELOG.md` 提取最新版本号写入 `games.json`，支持智能复用未改动的 `ModHub_stub.exe`（<1s 重封包）与内容变更自动快照（`--auto-snapshot`）。
- **新增实时监听模式（`--watch`）**：支持监听所有子项目源码、DLL、`CHANGELOG.md` 与大厅源码，文件一更新即自动增量重编译并同步 `dist\ModHub.exe`。
- **子项目打包钩子联动**：在 `dead sector\tools\pack.py` 与 `mortuus\.tmp\pack2.py` 中接入自动回调，每次打包独立 EXE 时同步刷新 `dist\ModHub.exe`。
- **全局强制同步规则**：新增 `C:\Users\cxk\.gemini\config\rules\modhub-auto-sync.md`（`trigger: always_on`），确保未来任意开发会话改动子项目时强制同步更新 `ModHub`。

## [v1.0.0] - 2026-12-07 — 首个聚合单文件版本
- **整合双游戏修改器**：将 `DeadSectorMod v1.5.1 (CL-15522, UE5)` 与 `MortuusMod v3.5.2 (Unity IL2CPP)` 封装进单文件 `dist\ModHub.exe`。
- **数据驱动多载荷格式 (`MODHUB_BUNDLE_v1`)**：采用尾部 32 字节定长 Footer + UTF-8 Manifest + 流式 DLL 提取，支持通过 `games.json` 零 C++ 改动扩展更多游戏。
- **暗色玻璃桌面 GUI 聚合大厅**：960×640 圆角暗色玻璃无边框窗口，支持整栏拖动、`[ 简 | 繁 | EN ]` 三语切换、单游戏注入/热重载/安全卸载/配置目录/启动路径记忆、后台自动守候注入（带手动卸载 PID 防回注保护）与实时自动换行日志。
- **精准后台卸载同步**：为 `MortuusMod` 补齐 `Local\MortuusMod_Alive` 互斥锁与 `Local\MortuusMod_Unload` 命名事件，实现两款游戏后台无焦点独立卸载与热重载。
- **联动构建与快照工具链**：新增 `tools/build.py`（联动检测原仓库源码变动、零警告编译与 SHA-256 双向校验）与 `tools/snapshot.py`（一键备份与回退）。
