# Piano MultiBoot

**简体中文** | [English](README.en.md)

[![CI & Release](https://github.com/jcs233/piano-multiboot/actions/workflows/ci-release.yml/badge.svg)](https://github.com/jcs233/piano-multiboot/actions/workflows/ci-release.yml)
[![Device](https://img.shields.io/badge/Device-Xiaomi%20Pad%208%20Pro%20(piano)-38bdf8.svg)](docs/ARCHITECTURE.md)
[![SoC](https://img.shields.io/badge/SoC-Snapdragon%208%20Elite%20(SM8750)-f59e0b.svg)](docs/ARCHITECTURE.md)
[![Protocol](https://img.shields.io/badge/Protocol-PIANO--MULTIv2%20%2B%20PIANO--UEFIv1-10b981.svg)](docs/ARCHITECTURE.md)
[![License](https://img.shields.io/badge/License-BSD--2--Clause--Patent-6366f1.svg)](LICENSE)

面向 **小米平板 8 Pro（`piano` / 骁龙 8 至尊版 SM8750）** 的统一多系统 **Pre-UEFI 引导链、Android WebUI 模块与 PC 纯 Python 离线管理工具**。

基于「合体 BOOT」架构，在**不擦除原厂 `dtbo`、不破坏原厂 HyperOS 与 Recovery** 的前提下，于单个 96 MiB `boot` 分区内动态承载 **1 ~ 6 个系统 / UEFI 条目**（条目 0 固定为原厂 Android + 最多 5 个可自由增删的 Windows / Linux / macOS / 自定义 UEFI），并支持随时**逐字节无损还原原厂 `boot`**。

## 界面预览

本分支基于 [SKI-NIGHT/piano-multiboot](https://github.com/SKI-NIGHT/piano-multiboot)，参考 [Miuix](https://github.com/compose-miuix-ui/miuix) 的配色与控件。WebUI 使用本地 HTML、CSS、JavaScript 和 SVG，随系统切换深浅主题。开机选单使用 C 直接绘制，无需联网或加载字体。

| 启动选择 | Pre-UEFI 开机选单 |
| --- | --- |
| ![启动选择](docs/screenshots/web-boot.png) | ![开机选单](docs/screenshots/selector.png) |

[深色条目管理](docs/screenshots/web-entries.png) · [窄屏布局](docs/screenshots/web-mobile.png) · WebUI 使用模拟数据，选单截图来自主机端帧缓冲渲染。

在「启动选择」中，设备状态卡显示已经保存的启动项。选择其他系统时会标注「未保存」，点击「保存并重启」可在确认窗口核对目标。开机选单中按音量键移动选择，短按电源键启动，同时短按两个音量键并松开可暂停或恢复倒计时。连接磁吸键盘后也可用方向键或数字键选择，按 `Enter` 启动，按 `Esc` 暂停或恢复。

### 开机选单方向

在 WebUI 的「启动选择」→「开机选单方向」中，默认选择 **跟随小米开机画面**。升级后若控件不可用，先点击「同步引导组件」。

- 进入选单时，选择器从小米引导程序留下的首屏画面中识别 Mi 标志及底部文字的方向。每次开机独立判断一次，显示选单后保持该方向。识别过程只读取内存。
- 首屏为空、被替换或线索不明确时，选单使用上次在 WebUI 点「保存」或「保存并重启」时记录的屏幕方向。无记录时默认横屏。你也可以手动锁定 0°、90°、180° 或 270°。
- 识别依赖小米固件交接时的画面。若屏幕旋转完全由显示控制器完成，像素本身可能无法反映实际角度。已通过模拟首屏测试，尚未在真机验证。可在横屏时保存自动模式，再将平板竖起冷启动，比较第一屏 Logo 和选单方向。
- PC 离线工具的 `install` 和 `switch` 命令也支持 `--menu-rotation`。例如 `auto:90` 会优先识别首屏，识别失败时使用竖屏。`90` 会固定使用竖屏。

[竖屏开机选单预览](docs/screenshots/selector-portrait.png)

### 开机选单语言

- **设置默认语言**　打开 WebUI 的「启动选择」→「开机选单语言」，选择「简体中文」或「English」，再点「保存」。默认使用简体中文。右上角的语言按钮只切换 WebUI。
- **临时切换**　开机选单出现后，同时按住音量加、减键 1 秒，或按磁吸键盘的 `L` 键。切换后保留当前选项。倒计时从 5 秒重新开始，已暂停时仍保持暂停。下次开机使用保存的语言。[查看英文选单](docs/screenshots/selector-en.png)
- **升级旧版**　安装新版模块后，如果语言选项不可用，请在 WebUI 点击「同步引导组件」，让当前槽位使用双语版 `selector.bin`。
- **PC 离线设置**　使用本分支的双语选择器时，`install` 和 `switch` 命令支持 `--menu-lang zh` 或 `--menu-lang en`。例如 `python3 tools/piano_multiboot_offline.py switch -i boot_mb.img -o boot_en.img --menu-lang en`。

> [!IMPORTANT]
> **致谢与上游声明（Project SunUEFI）**
> 本项目的「合体 BOOT」零擦除 `dtbo` 架构、原厂无损还原目录思路、骁龙 8 Elite (`piano`) Pre-UEFI 实践、Linux 侧 `PianoUEFI-product.fd` / `SUNUEFI-APPv1` 兼容及磁吸键盘固件参考，均深受并基于 **[Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)**（`slwyts/Project-SunUEFI`）的开创性工作。特此致谢！

---

## 工作原理

原厂 Android GKI 内核保持原位，仅通过头部跳转进入裸机 Pre-UEFI 选择器（`selector.bin`，位置无关、零重定位、`< 128 KiB`），同一 96 MiB `boot` 内顺序封存 8 KiB 原子请求页、全部 `PIANO-UEFIv1` 条目载荷与 `PIANO-RSTRv1 v3` 无损还原目录：

```mermaid
flowchart LR
    ABL["Xiaomi XBL / ABL"] --> SEL["Pre-UEFI 选择器<br/>PIANO-MULTIv2 · 60fps · Piano UI<br/>音量键 / 磁吸键盘 1~6"]
    SEL -->|"条目 0 (5s 默认)"| AND["原厂 Android GKI<br/>HyperOS 完整保留"]
    SEL -->|"KIND=AUXOS"| WIN["AuxiliaryOS<br/>fast-EFI v3 + TZC5<br/>Windows 11 ARM64"]
    SEL -->|"KIND=UEFI_SUNUEFI"| LIN["SunUEFI (EDK2)<br/>SimpleInit APPv1<br/>Linux"]
    SEL -->|"KIND=UEFI_RAW"| MAC["Project Mu / EDK2 / UniXNU<br/>自带 BootShim + UEFI FD"]
```

完整二进制协议见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)。

---

## 核心特性

- **裸机 60fps Pre-UEFI 选单 (`selector/`)**：3200×2136 抗锯齿矢量 UI（按可见条目自适应排列 1–6 张卡片），支持 **音量键** 与 **WN8030 原装磁吸键盘**（方向键 / `1..6` / `Enter` / `Esc`）；开机 logo 出现后按任意音量键可强制进入多系统选单并显示全部条目。
- **4 类统一精确导入 (`PIANO-UEFIv1`)**：256 B 自校验头 + SHA-256 + 内嵌 Pogo 固件校验，自动识别：
  1. 原生 `.uefi` 容器；
  2. 官方 SunUEFI（96 MiB `SUNUEFI-SPLITv1` 合体 `boot.img` 或独立 `SunUEFI-UEFI-Fastboot.img`）；
  3. AuxiliaryOS `.img`（`ANDROID!` v0–v2，兼容紧凑版及 96 MiB + AVBf 分区镜像，支持直启 Windows）；
  4. 自带 BootShim 的第三方 UEFI 镜像（裸镜像或 `ANDROID!` 封装的 Project Mu / EDK2 / UniXNU，自动剥离 fastboot 外挂 DTB；拒绝无 BootShim 的裸 `.fd`）。
- **8 KiB 原子请求页 (`PIANO-NEXTv1` v2/v3)**：双页乒乓写入 + CRC32，仅修改 4 KiB 即可切换默认启动项、显示/隐藏条目或开关**关机插电自动充电模式**；重装或条目改名按唯一 `payload_sha` 保留状态。
- **可选关机插电自动充电**：开启后，从 Windows / Linux / macOS 或拔线关机状态插入 USB 充电器时，选择器按 `bootinfo.pureason` 精确识别冷插电唤醒，原地向内存 `bootconfig` 注入 `androidboot.mode = "charger"` 并拉起原厂 Android 充电界面（长按电源键仍正常进入原定系统，按音量键照常唤出多系统选单）。
- **直读 BOOT 重打包与无损还原 (`PIANO-RSTRv1` v3)**：每次打包强制执行 96 MiB 内存往返自检与写回校验，`/data` 满盘时仍可无损还原原厂 `boot`；已安装 MultiBoot v2 后的组件更新、增删改条目与非活动槽位预装均**直接从当前 `boot` 提取条目**，磁盘 `/data/adb/piano-multiboot/entries/` 仅作首次安装暂存与 OTA 恢复备份并自动回收孤儿文件；从官方 `SUNUEFI-SPLITv1`（含 `SUNUEFI-RSTRv1`）迁移时自动保留内置 `LINUX` 条目。
- **双页平板 WebUI 与智能升级 (`module/`)**：兼容 KernelSU / SukiSU / Magisk，分为「启动选择」（默认首页）与「条目管理」两页，适配平板横竖屏分屏；首屏毫秒级实时读取 `boot` 元数据与组件匹配状态，同开机周期复用 `last-check.json` 免重复全盘深检且只读巡检不阻塞写操作；支持 A/B OTA 检测预装、开机组件不一致通知及 GitHub `updateJson` 更新检测。
- **PC 纯 Python 离线工具 (`tools/`)**：[piano_multiboot_offline.py](tools/piano_multiboot_offline.py) 零第三方依赖、纯文件输入/输出（零设备读写），打包结果与 C 版 `piano-multiboot-repack` **96 MiB 逐字节一致**。

---

## 快速开始

### 方式一：Android 模块（KernelSU / SukiSU / Magisk）

从本分支的 [GitHub Releases](https://github.com/jcs233/piano-multiboot/releases/latest) 下载。刷入前请备份当前系统版本的原厂 `boot.img`。

| 文件 | 说明 |
| --- | --- |
| **`Piano-MultiBoot-Lite-v2.2.0.zip`** | Android 模块（内置 Selector、静态 ARM64 工具与 WN8030 键盘固件，不含第三方系统镜像）。 |
| **`piano-multiboot-offline-pc-v2.2.0.zip`** | 跨平台 PC 纯 Python 离线工具包（含 `piano_multiboot_offline.py` 与 `payload/`）。 |
| `SHA256SUMS.txt` / `update.json` | 校验和与管理器自动更新元数据。 |

**安装与升级步骤：**
1. 在 KernelSU / SukiSU / Magisk 中刷入 `Piano-MultiBoot-Lite-v2.2.0.zip`：
   - **首次安装 / SunUEFI 旧版迁移 / PC 外部刷入的自定义 BOOT**：刷入阶段**绝不修改 `boot`**；
   - **本模块管理的 MultiBoot v2 老用户升级**：通过归属与内核校验后，刷入阶段自动无损同步当前槽位引导组件并保留全部条目与设置，**重启 1 次**即可让新版模块与新版 `selector.bin` 同步生效（若校验跳过或异常则自动降级为重启后在 WebUI 手动同步）。
2. 重启一次 Android 激活模块，打开 **WebUI**：
   - **首次安装**：切至「条目管理」点击 `+ 新增` 导入镜像，完成后点击顶部 **「立即安装」**；
   - **从官方 SunUEFI 迁移**：检测到 `SUNUEFI-SPLITv1`（含 `SUNUEFI-RSTRv1`）时无需预先导入，直接点击 **「立即升级」** 即可自动保留内置 `LINUX` 条目；
   - **日常使用**：默认进入「启动选择」即可一键切换默认系统、开关 **「关机插电充电」**（需 `selector.bin` 与当前模块同步）或重启；OTA 更新前可在 WebUI 一键预装非活动槽位；
   - **恢复原厂**：点击「条目管理」底部的 **「还原原厂 BOOT」** 或直接卸载模块即可逐字节还原。

> [!NOTE]
> 如当前设备为早期过渡格式（`PIANO-MULTIv1` / `PIANO-DUALv1` 等），请先刷回同版本原厂 `boot` 再安装 `v2.2.0`。

### 方式二：PC 端纯 Python 离线工具（零设备读写）

任意装有 Python 3.8+ 的电脑均可离线处理 96 MiB `boot.img`（解压 `piano-multiboot-offline-pc-v2.2.0.zip` 后去掉示例中的 `tools/` 前缀即可）：

```bash
# 查看 96 MiB boot.img 状态（原厂 / MultiBoot v2 / SunUEFI 合体）
python3 tools/piano_multiboot_offline.py status boot_stock.img

# 离线打包（输出到新文件，不覆写原文件；--entry 格式："名称|图标|强调色|路径"）
python3 tools/piano_multiboot_offline.py install -i boot_stock.img -o boot_mb.img --payload-dir payload \
  --entry "WINDOWS|windows||AuxiliaryOS.img" \
  --entry "LINUX|linux||SunUEFI-UEFI-Fastboot.img"

# 增删 / 升级 / 切换默认目标、隐藏状态与关机插电充电模式
python3 tools/piano_multiboot_offline.py add -i boot_mb.img -o boot_3os.img -f ProjectMu.img --name "UEFI" --icon uefi
python3 tools/piano_multiboot_offline.py upgrade -i boot_3os.img -o boot_upg.img -e windows -f AuxiliaryOS_new.img
python3 tools/piano_multiboot_offline.py switch -i boot_upg.img -o boot_win.img --target windows --hide uefi --usb-charger 1
python3 tools/piano_multiboot_offline.py remove -i boot_win.img -o boot_2os.img -e uefi

# 导出内置 .uefi 容器 / 无损还原原厂 96 MiB boot.img
python3 tools/piano_multiboot_offline.py extract-entries -i boot_mb.img -d ./exported_uefi
python3 tools/piano_multiboot_offline.py restore -i boot_mb.img -o boot_restored_stock.img
```

### AuxiliaryOS 的 Windows 直启

- 在 WebUI 导入/升级 AuxiliaryOS 或点击条目右侧的滑杆设置按钮 可开关「自动启动 Windows」及设置 AuxiliaryOS 菜单等待秒数（`0` 秒跳过菜单、`1–60` 秒倒计时；仅在存在唯一 Windows Boot Manager 时自动启动）。
- PC 离线工具可直接原地修改现有 BOOT，无需重新导入源文件：

```bash
python3 tools/piano_multiboot_offline.py windows-direct -i boot_mb.img -o boot_direct.img -e windows --direct-windows 1 --windows-menu-seconds 0
```

> 条目名称四端统一规范：`1 ~ 15` 位 ASCII（`A-Z`、`0-9`、空格、`-`、`_`、`.`、`+`，至少含一个字母或数字），禁止保留名 `ANDROID` 与重名。

---

## 从源码构建与测试

```bash
# 依赖：clang/lld/llvm-objcopy + libfdt (selector), aarch64-linux-gnu-gcc + gcc (CLI), python3 >= 3.8, zip, node (run_tests.sh)
PIANO_GITHUB_REPO=jcs233/piano-multiboot bash build_all.sh  # 一键构建 selector + CLI + pogo_fw.lz4 + 全部发布产物至 build/release-dist/
bash tests/run_tests.sh    # 运行 12 阶段自闭环测试（可选 PIANO_REAL_IMAGES_DIR 跑真实镜像 C/Python 逐字节对拍）
```

请使用普通用户运行自测，以便模拟只读目录。另可在已安装 Playwright 与 Chromium 的环境中运行 `node tests/test_webui.cjs` 验证 WebUI。指定 `PIANO_SCREENSHOTS=build/screens` 可保存截图，`CHROMIUM_PATH` 可指定浏览器路径。

**仓库目录**：`selector/`（裸机 Pre-UEFI 选择器）、`android-tools/`（静态 ARM64/Host C CLI）、`aux-fastefi/`（AuxiliaryOS fast-EFI v3 与 TZC5 补丁）、`module/`（Android 模块脚本与 WebUI）、`tools/`（Python 离线工具与构建打包脚本）、`tests/`（自闭环测试套件）、`vendor/sunuefi/`（第三方固件声明）。

**第三方固件声明**：发布产物内置从固定 SunUEFI 提交校验转换的 WN8030 原厂键盘固件（`pogo_fw.lz4`），该固件不适用本项目 BSD 源码许可，详见 [vendor/sunuefi/README.md](vendor/sunuefi/README.md)。源码构建可通过 `python3 tools/prepare_pogo.py --download -o build/pogo_fw.lz4` 获取。

---

## 致谢与许可证

- **[Project SunUEFI](https://github.com/slwyts/Project-SunUEFI)**（`@slwyts` 及贡献者）：合体 BOOT 与无损还原目录架构、`piano` EDK2 / SimpleInit 生态及 WN8030 键盘固件支持。
- **[UniXNU](https://github.com/UniXNU/UniXNU)** / **AuxiliaryOS** / **EDK2 (`mu_basecore`)** / **[KernelSU](https://github.com/tiann/KernelSU)** / **SukiSU** / **Magisk**。

本项目代码采用 **[BSD-2-Clause-Patent](LICENSE)** 许可证发布；再分发请保留原版权声明并遵守上游署名要求。
