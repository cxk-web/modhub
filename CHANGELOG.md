# Changelog — ModHub

## [v1.5.1] - 2026-12-29 — 全游戏 Steam 热更巡检与双游戏同步适配
- **同步内置 `DeadSectorMod v1.9.1 (CL-18352)`**：全量适配 `DEAD SECTOR Demo` `2026-12-25` Steam 更新（BuildID `27651381`，`159,331,328 B`），重定位全部 6 个全局 RVA、38 个原生函数 RVA、8 组内联挂钩序言字节与 `ZCharacter / ZCharacterMovementComponent / ZGameState / ZWeaponComponent / ZEnemy (sz=0xA260)` 结构偏移，实机注入与安全卸载验证通过。
- **同步内置 `ProbablyStolenMod v1.4.5`**：全量审计并适配《深空当铺：可能是偷的》Steam 热更（BuildID `27617545`，`Assembly-CSharp.dll` `5,493,504 B`），核验全部 `71` 类 / `198` 字段 / `170` 方法签名，并修复 `StoreUIManager.SetTypewriterSpeed()` 0 参调用与 `dialogSpeed` 无损还原。
- **巡检确认 `MortuusMod v3.8.0`（BuildID `27561373`）与 `DeadZoneMod v1.1.0`（BuildID `26786248`）零版本漂移**，全部 4 款载荷通过 `tools/build.py --check-fresh` 零漂移门禁与 SHA-256 双向校验。

## [v1.5.0] - 2026-12-23 — 全系列柔光深炭护眼新 UI · 免费开源与反馈入口 · 同步两大游戏热更适配
- **全系列升级柔光深炭 · 低饱和冰蓝灰护眼新 UI**：`ModHub` 大厅与全部 4 款内置修改器统一告别高饱和紫青霓虹，升级为中性深炭面板（`#111318` / `#171A21` / `#1E222B`）、冷静石墨标题栏、低眩光文字层级（`#E6EAF2` / `#9AA3B5`）与克制冰蓝强调色（`#5B8DEF` / `#8AB8F8`）。
- **统一免费开源标签与 GitHub / Bug 反馈入口**：大厅左侧栏、全部 4 张游戏卡片操作行（由 `games.json` 的 `repoUrl` 数据驱动）、右侧面板及 4 款游戏内菜单均新增「免费开源 · 严禁倒卖」胶囊、矢量 GitHub 仓库按钮与「反馈 Bug」直达 GitHub Issues 按钮。
- **同步内置最新热更适配版 4 款修改器**：
  - **`DeadSectorMod v1.9.0 (CL-18352)`**：全量适配 `DEAD SECTOR Demo` `CL-18352` 更新（全部 RVA/偏移/7 组 Hook 序言重定位 + 新增 7 项共 40 项战地升级 + 47 件武器工具）；
  - **`MortuusMod v3.8.0`**：全量适配 `Mortuus Demo` `2026-12-21` 圣诞活动更新（42 类 / 34 字段 / 110 方法 IL2CPP 混淆符号全量重映射）；
  - **`DeadZoneMod v1.1.0`** & **`ProbablyStolenMod v1.4.4`**：同步柔光深炭新 UI 与开源反馈入口。

## [v1.4.0] - 2026-12-23 — 新增《深空当铺：可能是偷的》+ 同步 DeadSectorMod v1.8.2 与静态运行库门禁
- **新增收录第 4 款游戏 — 《深空当铺：可能是偷的》(Probably Stolen / `ProbablyStolenMod v1.4.3`, Unity Mono)**：内置 `Ctrl+F` 功能搜索、资金/净化/闭店、议价/土豪/UL/VIP、极品满修/重估/套装包/刷物、星站事件/派系、养鼠基因/耗材补满/战斗与预设调试。
- **内置 DeadSectorMod 升级至 `v1.8.2 (CL-16282)`**：完成 22 项全量代码体检修复（跨线程 Toast 锁与 `SeqCam` 内存栅栏、7 组内联挂钩在途排空卸载、武器/第三人称完整还原、切图缓存重置、客机本机识别、独立离屏拖拽缓存与启动器超时/自匹配加固）。
- **大厅与构建门禁加固**：完善游戏窗口识别、配置与大厅界面交互；`tools/build.py` 与 `--check-fresh` 接入 PE 静态运行库依赖校验（确保 `ModHub.exe` 及全部内置 DLL 仅依赖系统 DLL、零第三方运行库依赖）。
- **保持内置 `MortuusMod v3.7.1` 与 `DeadZoneMod v1.0.5`**，全部 4 款载荷通过 `tools/build.py --check-fresh` 零漂移与 SHA-256 双向校验。

## [v1.3.1] - 2026-12-13 — 取消路径启动 + 同步零卡顿拖动版三大修改器
- **取消路径启动功能**：移除卡片「设置游戏路径 / 修改路径 ✓」按钮、文件选择框、`--launch` CLI 参数与 `hub.ini` 路径持久化；底部卡片重构为对称三按钮布局（`一键注入 / 热重载修改器 / 等待游戏启动`、`安全卸载`、`配置目录`），更聚焦运行中注入与后台自动守候。
- **同步内置零卡顿拖动版三大修改器**：同步内置 **`DeadSectorMod v1.8.1 (CL-16282)`**、**`MortuusMod v3.7.1`** 与 **`DeadZoneMod v1.0.5`**（三款游戏内菜单均已升级离屏像素缓存拖动与 DWM 节流优化，彻底消除拖动卡顿）。

## [v1.3.0] - 2026-12-13 — 同步内置 MortuusMod v3.7.0 与 DeadSectorMod v1.8.0 + 专属应用图标
- **内置 MortuusMod 升级至 `v3.7.0`**：新增 1500px + 360° 全向自瞄/子追、实时 17 部位骨骼矩阵贴合 ESP 与近距离摆头零延迟子追、巨型普通僵尸（`1.45x`）与 Boss 爆头适配、2D 旋转雷达/屏外箭头/队友 ESP/自定义准星与零 Hook 命中爆头反馈、`LightingRig.rie` 真去雾/全亮夜视、7 种实时天气、自由视角（Freecam）、单人/房主子弹时间、僵尸 `0.3x–3.0x` 体型与受击盒同步缩放、联机点名操控与 7Hz `mm_cmd` 通道、7 部位 + 6 配色角色换装、根治 Unity 6 64 位第三视角闪退，并清理全部 3 项无效功能。
- **内置 DeadSectorMod 升级至 `v1.8.0 (CL-16282)`**：新增武器深度改装（强附魔 4 元素/全自动/活体连穿/20x 弹丸/8 槽扩容/枪匠 Mark V 满级/战地升级重置）、联机全队持续增益（全队无敌/自动急救/无限弹药手雷/全队配枪与战地升级）、房主防飞天/防异常刷怪炸房守护与选中玩家冻结/原生踢人。
- **桌面大厅体验打磨**：为 `ModHub.exe` 内嵌专属应用程序图标（`assets/` + `src/modhub.rc` + `tools/gen_icon.py`）并优化 UI 细节，保持内置 DeadZoneMod `v1.0.5`，通过 `tools/build.py --check-fresh` 全量零漂移与 SHA-256 双向校验。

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
