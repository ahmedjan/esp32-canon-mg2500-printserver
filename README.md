# ESP32-S3 Canon MG2500 无线打印服务器

[![build](https://github.com/ahmedjan/esp32-canon-mg2500-printserver/actions/workflows/build.yml/badge.svg)](https://github.com/ahmedjan/esp32-canon-mg2500-printserver/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/ahmedjan/esp32-canon-mg2500-printserver)](https://github.com/ahmedjan/esp32-canon-mg2500-printserver/releases)
[![license](https://img.shields.io/github/license/ahmedjan/esp32-canon-mg2500-printserver)](LICENSE)

把只有 USB 口的 **Canon PIXMA MG2500 系列**（MG2510–MG2590）变成一台真正的网络打印机：插上 ESP32-S3，iPhone / iPad / Mac / Android / Windows 全部**免驱直接打印**，还附带**扫描**和**网页端**。换 WiFi 不用重新烧录，在网页里改就行。

> 本项目基于 [ngxson/esp32-usb-to-airprint](https://github.com/ngxson/esp32-usb-to-airprint)（MIT）二次开发，保留了原作者的全部驱动与协议实现。上游 README 原文见 [README_UPSTREAM.md](README_UPSTREAM.md)。

---

## 为什么需要它

MG2500 是典型的 **host-based（GDI）打印机**：打印机本身不含页面描述语言，PCL/PostScript 直通方案对它无效，必须由主机完成栅格化。本项目把 Gutenprint / SANE 的 PIXMA 协议移植进 ESP32-S3 固件，**在板子上直接生成 Canon 私有的 IVEC/BJL 打印流**，因此不需要在任何电脑上装 Canon 驱动。

```
iPhone / Android / PC  ──AirPrint / IPP / Mopria──▶  ESP32-S3  ──USB──▶  Canon MG2500
                                                      │
                                     网页端（打印 / 扫描 / 设置 WiFi）
```

## 这个分支做了什么

在上游基础上增加了**运行时配网**和**开箱即用的稳定性修复**：

| 功能 | 说明 |
|---|---|
| 网页改 WiFi | 设置页 `Settings → WiFi network`：扫描周边网络、选网、填密码、保存后自动重连。凭据存 NVS，断电不丢 |
| 配网热点兜底 | 连不上任何网络时自动开热点 `CanonPrint-XXXX`，浏览器打开 `http://192.168.4.1/` 配网，**无需重新编译** |
| 凭据回退 | 设置页 `Use .env network` 一键回到编译时写死的网络 |
| Flash 参数修正 | 部分 N16R8 板子在 `QIO + 80MHz` 下 bootloader 静默死循环，已固定为 `DIO + 40MHz`（见 `platformio.ini`） |
| 预编译固件 | `release/` 下提供合并好的单文件镜像，一条命令烧录，不用装 PlatformIO |

## 硬件

- **ESP32-S3-N16R8**（16 MB Flash + 8 MB Octal PSRAM），带两个 USB-C 口：一个 `COM`/`UART`（CH343），一个 `USB`（原生 OTG）
- Canon MG2500 系列打印机（USB-B 线）
- 一个 USB-A 母转 USB-C 公 的 OTG 转接头

> **关键**：打印机必须接在板子**标 `USB` 的原生 OTG 口**上；`COM` 口是 USB 转串口，不能做 Host。不少板子还需要把 `USB-OTG` 焊盘短接，打印机靠 USB 的 5V 判断“被插入”。

## 烧录（推荐：预编译固件）

1. 装 esptool：`pip install esptool`
2. 拔掉打印机，用数据线把电脑接到板子的 **`COM`/`UART`** 口（或原生 `USB` 口都行）
3. 运行：

```bat
:: Windows
release\flash.bat COM6
```

```bash
# macOS / Linux
./release/flash.sh /dev/ttyUSB0
```

> 如果报 `No serial data received` 或写到一半掉线，多半是线材/端口问题：换一根能传数据的短线上，或改用板子的原生 `USB` 口烧录（本次开发中 CH343 那个口反复掉线，原生 USB 口一次成功）。

## 从源码编译

```bash
git clone https://github.com/ahmedjan/esp32-canon-mg2500-printserver.git
cd esp32-canon-mg2500-printserver
pip install platformio

cp .env.example .env      # 填入 2.4GHz WiFi 的 SSID / 密码（也可留空，首次启动开热点配网）
pio run -e esp32s3        # 首次会下载 ESP-IDF 工具链
pio run -e esp32s3 -t upload --upload-port COM6
```

`.env` 里的 `WIFI_SSID` / `WIFI_PASSWORD` 只是**出厂默认值**，运行时在网页里改过的配置存在 NVS 里，优先级更高。

## 首次使用

板子上电后：

1. **配网**：设置页 `http://<板子IP>/` → `Settings` → `WiFi network`，或直接连热点 `CanonPrint-XXXX` 打开 `http://192.168.4.1/`
2. **iPhone / iPad**：任意文档或图片 → 分享 → 打印 → 选择 `Canon MG2500 (ESP32)`
3. **Mac**：系统设置 → 打印机与扫描仪 → 添加 → 选择局域网里的 `Canon MG2500 (ESP32)`
4. **Android**：系统打印服务（Mopria / 默认打印服务）里选择同名打印机
5. **Windows**：设置 → 打印机和扫描仪 → 添加设备 → **我需要的打印机不在列表中** → **按名称选择共享打印机** → 输入
   `http://<板子IP>:631/ipp/print` → 驱动选 `Microsoft IPP Class Driver`
6. **扫描**：iPhone「文件」App → 扫描；或网页端扫描；或按一下板子的 `BOOT` 键（双按是打印测试页）

## 已知限制

- 只支持 **2.4 GHz** WiFi
- 固件只提供 IPP（631），**没有 RAW 9100**；Windows 请按上面的 IPP 方式添加，用标准 TCP/IP 端口加是打不出来的
- 只支持 A4 / Letter，300 / 600 dpi
- MG2500 带扫描仪会占满 ESP32-S3 的全部 8 个 USB host 通道，因此不能再通过 USB hub 挂第二台打印机
- 墨量：黑色为 `LOW` 时 IPP 会上报 `marker-supply-low-warning`

## 排错

| 现象 | 原因 / 处理 |
|---|---|
| 板子反复重启、串口无任何日志 | Flash 模式不对。确认烧录时用 `--flash_mode dio --flash_freq 40m` |
| `ClearCommError / 拒绝访问` | 串口被别的软件占用，或线材只供电不传数据 |
| 网页打不开、手机也搜不到 | 没连上 WiFi：连 `CanonPrint-XXXX` 热点重新配网 |
| 打印无动作但作业显示完成 | 打印机没接在原生 `USB` 口，或 `USB-OTG` 焊盘未短接（打印机没拿到 VBUS 5V） |

## 致谢与许可

- 上游项目：[ngxson/esp32-usb-to-airprint](https://github.com/ngxson/esp32-usb-to-airprint)，作者 Xuan-Son Nguyen，MIT
- 打印/扫描协议来自 [Gutenprint](https://gimp-print.sourceforge.io/) 与 [SANE](http://www.sane-project.org/) 的 pixma backend，以及 Canon cnijfilter
- 本项目同样以 **MIT** 发布，详见 [LICENSE](LICENSE)

---

## English

Turn a **Canon PIXMA MG2500 series** (MG2510–MG2590) — a USB-only, host-based inkjet with no page description language — into a real network printer with an **ESP32-S3**. iPhone, iPad, Mac, Android and Windows print **driverlessly** over AirPrint / IPP / Mopria, and the board also scans.

**This fork** is based on [ngxson/esp32-usb-to-airprint](https://github.com/ngxson/esp32-usb-to-airprint) (MIT) and adds:

- **WiFi settings in the web UI** — scan, pick a network, type the password, save and reconnect. Stored in NVS, survives reboots, no rebuild needed.
- **Setup access point fallback** — if the board cannot reach its network it opens `CanonPrint-XXXX`; browse to `http://192.168.4.1/` to configure it. `Use .env network` reverts to the compiled-in credentials.
- **Flash mode fix** — some N16R8 boards boot-loop silently with `QIO + 80 MHz`; pinned to `DIO + 40 MHz` in `platformio.ini`.
- **Prebuilt image** in `release/` — flash one file with one command.

Quick start: `pip install esptool`, connect the board, run `release/flash.bat COM6` (or `./release/flash.sh /dev/ttyUSB0`). Then open the board's IP, go to *Settings → WiFi network*, and add the printer as an IPP/AirPrint device at `http://<board-ip>:631/ipp/print`.

The printer **must** be plugged into the board's native `USB` OTG port (not the CH343 `COM` port), and on many boards the `USB-OTG` solder jumper has to be bridged.

MIT licensed. All printer and scanner protocol work is upstream's; see [README_UPSTREAM.md](README_UPSTREAM.md) for the original documentation.
