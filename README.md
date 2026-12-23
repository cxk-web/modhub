<div align="center">

# 🧩 ModHub

#### 单文件多游戏暗色玻璃修改器聚合大厅 — 启动自动检测更新，一键注入热重载

[![Version](https://img.shields.io/badge/Version-v1.5.0-3B82F6?style=for-the-badge)](https://github.com/cxk-web/modhub/releases)
[![Games](https://img.shields.io/badge/Games-4_Bundled-10B981?style=for-the-badge)](#-收录游戏)
[![Auto Update](https://img.shields.io/badge/Auto--Update-Built--in-8B5CF6?style=for-the-badge)](#-软件内自动更新)

![C++17](https://img.shields.io/badge/C%2B%2B17-Win32_%2B_GDI%2B_%2B_WinHTTP-00599C?style=flat-square&logo=cplusplus&logoColor=white)
![Language](https://img.shields.io/badge/UI-简%20|%20繁%20|%20EN-D97706?style=flat-square)
![Bundle](https://img.shields.io/badge/Format-MODHUB__BUNDLE__v1-10B981?style=flat-square)
![Zero Deps](https://img.shields.io/badge/Single--File-Zero_Dependencies-6366F1?style=flat-square)

</div>

把多款游戏的独立修改器打包进**同一个单文件 `ModHub.exe`**，下载一次即可统一管理。支持启动自动检查版本并在软件内一键更新（直连 GitHub 优先 + 国内镜像自动回退），后续游戏更新再也不用手动上 GitHub 翻 Releases。

---

## 📋 收录游戏

| 游戏 | 引擎 | 内置修改器版本 | 核心能力 | 独立仓库 |
|---|---|---|---|---|
| 🎯 **DEAD SECTOR Demo** | UE5 | `v1.9.0 (CL-18352)` | 四套 ESP/骨架/视线 · 弹道自瞄/子追 · 40 战地升级/深度改装/枪匠/8 槽 · 传送/吸怪 · 全队无敌发枪/房主守护 | [dead-sector-mod](https://github.com/cxk-web/dead-sector-mod) |
| 🧟 **Mortuus Demo** | Unity IL2CPP | `v3.8.0` | 3D/世界 ESP · 2D 雷达/准星 · 360°自瞄/子追 · 78 牌/奇迹枪/Buff · 吸怪/隐身/体型 · 去雾天气/自由视角/变速 · 联机点名/换装/第三人称 | [mortuus-mod](https://github.com/cxk-web/mortuus-mod) |
| 🚀 **Deadzone Rogue 2 Demo** | UE5 | `v1.1.0` | 双独立 ESP · 自瞄/静默子追 · 四大奖励 · 武器/护甲自定义 · 护盾 · 9 元素伤害 | [deadzone-mod](https://github.com/cxk-web/deadzone-mod) |
| 🛸 **深空当铺：可能是偷的 (Probably Stolen)** | Unity Mono | `v1.4.4` | Ctrl+F 搜功能 · 资金/净化/闭店 · 议价/土豪/UL/VIP · 极品满修/重估/套装包/刷物 · 星站事件/派系 · 养鼠基因/耗材补满/战斗 · 预设调试 | [probably-stolen-mod](https://github.com/cxk-web/probably-stolen-mod) |

---

## 🚀 快速使用

1. 前往右侧 [**Releases**](https://github.com/cxk-web/modhub/releases) 下载单文件 **`ModHub.exe`**（仅需这一个文件，放到任意目录即可）。
2. 双击运行 `ModHub.exe` 打开暗色玻璃桌面大厅：
   - **已启动游戏**：直接点对应卡片的「一键注入」或右侧「智能一键注入运行中游戏」；
   - **未启动游戏**：打开右侧「后台自动守候注入」，启动游戏后窗口就绪自动注入。
3. 进游戏后按 **`INSERT`** 开关修改器菜单，按 **`END`** 安全卸载并还原全部修改。

> 以后只要有新版本发布，打开 `ModHub.exe` 会自动弹窗提醒，点「是」即可在软件内完成下载、校验、覆盖原文件并无缝重启。

---

## ✨ 核心特性

<table>
<tr><td>

### 🔄 软件内自动更新

> *"打开软件自动查新版，确认后一键下载校验并原地替换重启，彻底告别手动翻 GitHub。"*

- **启动自动检查 + 标题栏状态胶囊**：启动后后台静默查询 GitHub Releases 最新版本；顶部标题栏实时展示 `检查更新` / `已是最新 ✓` / `更新 vX.Y.Z ↑` / `下载中 XX%`，随时可手动点击触发。
- **直连优先 + 国内镜像自动回退**：基于 Windows 原生 `WinHTTP`（零第三方依赖，自动识别 Clash / v2rayN 等系统代理），直连 GitHub 失败时自动依次回退 `gh-proxy.com`、`ghfast.top`、`ghproxy.net`。
- **防污染完整性校验**：下载完成后强制校验 PE 头 (`MZ`) + `MODHUB_BUNDLE_v1` 尾部结构与内嵌 Manifest，拒绝镜像异常页面或残缺文件覆盖原程序。
- **原始路径精准覆盖**：自动透传 `--origin` 追踪原 `ModHub.exe` 位置，更新完成后自动释放单实例互斥锁并无缝重启至新版本。

</td></tr>
</table>

<table>
<tr><td>

### 🎨 暗色玻璃桌面大厅

> *"与游戏内修改器统一视觉语言，一眼看清每款游戏的运行与注入状态。"*

- **统一视觉与三语切换**：`960×640` 圆角暗色玻璃无边框窗口，顶部整栏可拖动，右上 `[ 简 | 繁 | EN ]` 分段胶囊即时切换全部界面语言。
- **后台自动守候 + 防回注保护**：开启「后台自动守候注入」后，检测到受支持游戏启动且窗口就绪 2.5 秒自动注入；若手动卸载或游戏内按 `END` 卸载，自动记住该 PID 不再强行回注。
- **精准无焦点按游戏卸载**：通过独立命名内核事件精准控制每款游戏的热重载与卸载，双开多款游戏互不误伤；各游戏配置独立保存在 `%LOCALAPPDATA%\<ModName>\`。
- **自动 `%TEMP%\ModHub\` 迁移 & UAC 自愈**：规避桌面/工作区路径下 `OpenProcess` 拒绝访问（`err=5`），权限不足时右侧提供一键管理员权限重启。

</td></tr>
</table>

<table>
<tr><td>

### 📦 单文件多载荷格式（`MODHUB_BUNDLE_v1`）

> *"零代码扩展新游戏，所有 DLL 全部封装进单个 EXE 并做 SHA-256 双向校验。"*

- **O(1) 尾部索引结构**：单文件末尾附带 32 字节定长 Footer + UTF-8 Manifest + 原始 DLL 载荷，启动瞬时加载，按需流式释放。
- **兼容 CLI 自动化参数**：

```powershell
.\ModHub.exe                              # 打开暗色玻璃桌面 GUI（默认）
.\ModHub.exe --list                       # 列出内嵌游戏、版本号与实时运行/注入状态
.\ModHub.exe --check-update               # 命令行检查 GitHub Releases 最新版本
.\ModHub.exe --auto                       # 自动识别并注入当前运行中的受支持游戏
.\ModHub.exe --game deadsector            # 定向注入指定游戏（deadsector / mortuus / deadzone）
.\ModHub.exe --eject all                  # 安全卸载全部（或指定游戏 ID）
```

</td></tr>
</table>

---

## 🛠️ 开发者说明（构建与同步工具链）

<details>
<summary><b>展开查看项目目录结构、联动构建与零漂移门禁命令</b></summary>

### 目录结构

```text
├── games.json              # 游戏注册表、版本号、自动更新仓库配置与编译参数
├── src/
│   ├── main.cpp            # 入口、CLI 分发、单实例互斥锁与 --origin 透传
│   ├── hub_types.h         # MODHUB_BUNDLE_v1 Footer、BundleMeta 与数据结构
│   ├── hub_bundle.h        # 零依赖 JSON 解析器、内嵌 Manifest 读取与 DLL 释放
│   ├── hub_config.h        # 本地 hub.ini 持久化与三语辅助
│   ├── hub_injector.h      # 进程检测、窗口就绪、精准卸载、注入与 Temp 沙箱重执行
│   ├── hub_updater.h       # 原生 WinHTTP 版本检查、多镜像下载、PE/Bundle 校验与自替换重启
│   └── hub_ui.h            # GDI+ 暗色玻璃分层窗口、卡片渲染与更新交互
├── tools/
│   ├── build.py            # 版本同步、增量编译、单文件封包、--watch 与 --check-fresh 门禁
│   └── snapshot.py         # 改前/改后源码与产物快照及一键回退
└── CHANGELOG.md            # 版本更新日志
```

### 常用构建与校验命令

需要 **MinGW-w64 (`g++` C++17)** 与 **Python 3**：

```powershell
# 同步各子项目版本号、增量编译并打包 dist\ModHub.exe（内容变化自动快照）
python tools\build.py --auto-snapshot

# 严格零漂移门禁（校验源码 mtime、DLL、CHANGELOG 版本、games.json、stub 与 dist\ModHub.exe）
python tools\build.py --check-fresh

# 常驻监听所有联动仓库与 ModHub 源码，保存即自动同步
python tools\build.py --watch
```

</details>

---

<div align="center">

[Releases 下载](https://github.com/cxk-web/modhub/releases) · [更新日志](./CHANGELOG.md)

Made by [@cxk-web](https://github.com/cxk-web)

</div>
