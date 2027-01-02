<p align="center"><img src="docs/images/logo.png" width="180" alt="吉祥物：脸是一块像素屏的小机器人"></p>

# ESP32-S3-Touch-RLCD-4.2B

[English](README_EN.md)

[![CI](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/actions/workflows/ci.yml/badge.svg)](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-black.svg)](LICENSE)

给微雪 ESP32-S3-Touch-RLCD-4.2B 从零重写的一套 1-bit 触摸系统：400 × 300 黑白反射屏、约 41,600 行 C++20、没有 LVGL，带沙盒化的 WebAssembly 第三方应用生态。

| | | |
|---|---|---|
| ![待机](docs/images/standby.png) | ![主屏幕](docs/images/home.png) | ![控制中心](docs/images/control_center.png) |
| ![天气](docs/images/weather.png) | ![计时器](docs/images/timer.png) | ![日历](docs/images/calendar.png) |
| ![音乐](docs/images/music.png) | ![照片](docs/images/photos.png) | ![助理](docs/images/assistant.png) |
| ![家居](docs/images/home_climate.png) | ![商店](docs/images/store.png) | ![2048](docs/images/game_2048.png) |
| ![待机指针表盘](docs/images/standby_analog.png) | ![设置](docs/images/settings.png) | |

以上截图来自 Linux 模拟器，和实物屏幕上的像素完全一致。

## 为什么从零重写

这块屏只有两种颜色、没有背光：半透明、阴影、灰色文字在这里都不存在，层次只能靠形状、抖动和动画来表达。所以整套系统是照着这块硬件从零手写的：

| 部件 | 规格 |
|---|---|
| 屏幕 | 400 × 300 1-bit 黑白反射式 LCD，119 ppi，无背光，电容触摸 |
| 主控与内存 | ESP32-S3 双核，8 MB PSRAM，16 MB Flash |
| 按键与音频 | BOOT 与 KEY 双按键，扬声器，麦克风 |
| 扩展与传感器 | 温湿度传感器，RTC，microSD 卡槽，电池 |

- **全栈自研**：`main/` 目录包含 1-bit 渲染器（`gfx`）、保留树控件库（`ui`）、系统外壳（`sys`）、后台服务（`svc`）和内置应用，共约 41,600 行手写 C++20（不含生成的字体、图标与图片表），关闭异常和 RTTI，不用 LVGL。
- **局部列刷新**：动画或手指拖动时面板以 32 Hz 刷新，画面静止时零刷新。一次 400 × 300 全屏重绘只需几毫秒，驱动比对前后帧缓冲后只发送发生变化的列。
- **1-bit 灰阶与深色模式**：灰阶靠 4 × 4 有序抖动模拟；深色外观直接反相整帧输出，照片则按反相预渲染以保持正常影调。
- **字体与图标**：Inter 搭配 Noto Sans SC（完整 GB 2312 字符集），图标来自 Framework7 Icons（MIT 许可）。

## 功能一览

系统外壳与交互：

- **待机（StandBy）**：三页横向滑动，包括小组件页（时间、天气、室内温湿度）、时钟表盘页（数字、指针、世界时间与农历，上下滑切换）以及照片页。
- **主屏幕**：4 × 2 图标网格加底部程序坞，日历和时钟图标实时走动，应用从图标位置缩放打开，末页为全部应用列表。
- **控制中心**：右上角下拉呼出，控制无线局域网、勿扰模式、深色外观、低电量模式、音量、正在播放以及计时器和闹钟。
- **语音助理**：接入小智（`xiaozhi.me`），长按侧键、按住底部横条或说出本地唤醒词“你好小智”（ESP-SR WakeNet）唤起，浮在当前页面上方；可通过 MCP 工具打开页面和路由、修改设置，以及列出、安装或卸载商店应用。
- **系统能力**：横幅通知、状态栏实时活动胶囊、全屏响铃界面、深色外观、运行时中英文切换（默认中文）、首次开机引导、双分区 OTA 升级与失败自动回滚（设置 → 通用 → 软件更新）。

内置应用：

- **时钟**：多组闹钟、秒表、计时器。
- **日历**：公历月视图、中国农历、二十四节气与传统节日。
- **天气**：基于 Open-Meteo 的逐小时预报、7 天趋势与空气质量，支持自填高德 Key 搜索地点。
- **照片**：内置 8 幅公有领域画作，并支持读取 SD 卡 `/photos` 中的 JPEG 与 PNG 图片。
- **音乐**：播放 SD 卡 `/music` 中的 MP3，内置央广各台、国际台、AsiaFM 与 BBC World Service 网络电台。
- **家居**：读取板载温湿度传感器并记录日/周历史曲线。
- **计算器 / 商店 / 设置**：标准计算器、签名第三方应用商店以及系统设置。

## 手势与按键

| 操作 | 响应 |
|---|---|
| 底部边缘上滑 | 回主屏幕；已在主屏幕上则进入待机 |
| 左缘向右滑 | 返回上一级 |
| 右上角下拉 | 打开控制中心 |
| 按住底部横条 | 呼出语音助理 |
| BOOT 键 | 回主屏幕 |
| KEY 键（侧键） | 短按：待机或唤醒；长按：语音助理 |

## 安装

1. 从 [Releases](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/releases) 下载 `*_usb.zip` 并解压。
2. 通过 USB 连接开发板。
3. 在解压目录中执行刷机命令（串口名按系统替换：Windows 为 `COMx`，macOS 为 `/dev/cu.usbmodem*`）：

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash @flash_args
```

- **在线更新**：首次刷机后，后续版本直接在设备“设置 → 通用 → 软件更新”中安装，采用双分区 OTA 并在失败时自动回滚。
- **microSD 卡（可选）**：MP3 音频放在 `/music`，JPEG 和 PNG 图片放在 `/photos`。

## 编写自己的应用

第三方应用以 WebAssembly 模块形式存放在 `/data/apps`，由 WAMR 快速解释器运行。应用使用 C 语言编写，只引入单一头文件 [sdk/rlcd.h](sdk/rlcd.h)，不依赖 libc 或 WASI，使用容器化的 `tools/build_wasm.sh`（wasi-sdk）即可编译：

```c
#include "rlcd.h"

static int taps;

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    char digits[12];
    rlcd_title("Hello");
    rlcd_section("", "");
    rlcd_row(1, "Tap me", rlcd_itoa(taps, digits), RLCD_NONE);
}

RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen;
    (void)value;
    if (id == 1) {
        taps++;
        rlcd_reload();
    }
}
```

编译出来的 `app.wasm` 只有 862 字节。在模拟器里试：把 `app.wasm`、`manifest.json` 和 30 × 30 的 `icon.pbm` 放进 `DIR/data/apps/<id>/`，再用 `build/host/sim --storage DIR` 启动。

### API 分级与沙盒

- **Level 1**：描述列表页面（标题、分组、行、开关与跳转），外观和系统设置一致。
- **Level 2**：增加列表行图标、异步确认框/菜单/文本输入弹窗（回调 `rlcd_answer`）、持久化存储、仅在应用可见时触发的定时器、横幅通知、可见性回调以及小智助理路由。
- **Level 3**：开放 400 × 300 全屏帧画布、1-bit 精灵图、原始触摸坐标和本地日期时间接口，用于编写游戏。
- **示例工程**：[sdk/examples](sdk/examples) 提供 `counter`（Level 1）、`notes`（Level 2），以及 `dodge` 和 `2048`（Level 3）。
- **沙盒约束**：每次回调都有指令预算（`sdk/rlcd.h` 中的 `RLCD_MIN_*` 宏定义了跨版本只增不减的下限，如 Level 1 回调 250,000 条指令、Level 3 单帧 100,000 条指令）。超出预算、越界访存或触犯资源上限会被立即终止，系统外壳弹出横幅提示。

### 应用商店

- 应用目录作为 GitHub Release `store` 标签的资产发布，使用 ECDSA P-256（micro-ecc）签名，固件内置在线公钥与离线备份公钥。
- 支持版本吊销、断电安全的双索引存储、单包拉取全部图标、截图预览、搜索与分类筛选。
- `tools/store_publish.py` 按设备的规则检查应用包，签名目录，并生成待上传的文件。

## 内部架构

除 [main/platform/esp32](main/platform/esp32) 之外的全部代码均为可移植 C++20，可编译为 Linux 无头模拟器，像素输出与实物屏幕逐像素一致。

- **渲染器（`gfx`）**：行主序 1-bit 画布（50 字节步长，高位在左），包含几何图元、位图缩放、有序抖动与字体回退链。
- **控件库（`ui`）**：保留视图树，任意节点变脏即重绘整帧再由驱动列差分刷屏；提供导航栈、动量滚动、上拉表单与全屏软键盘。
- **线程与服务（`sys` / `svc`）**：全部 UI 状态仅由单一 UI 线程读写；后台服务线程安全，耗时与网络操作在工作线程完成后递增版本号并调用 `hal::wakeUi()`。
- **调试控制台**：设备串口与模拟器标准输入共用同一套控制台命令（截图、触摸注入、状态查询），`tools/board.py` 与 `tools/simctl.py` 暴露完全一致的 Python API。
- **测试体系**：615 个 C++ 单元测试用例（`tests/unit`）、171 个模拟器 UI 场景测试（`tests/ui`，170 个测试函数和 1 个内联场景）、板上端到端测试（`tests/board/test_board.py`），配合 AddressSanitizer / UBSan 与同容器环境 GitHub Actions CI。

模块划分与控制台命令见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)，像素度量与动效规范见 [docs/DESIGN.md](docs/DESIGN.md)。

## 构建与测试

宿主机只需安装 Docker。所有编译、测试和烧录均在统一的 `espressif/idf:v5.5.3` 容器（Ubuntu 24.04、g++ 13、Python 3.12、ESP-IDF v5.5.3）内执行，与 CI 完全一致：

```sh
tools/env.sh make -C sim test -j                 # 单元测试
tools/env.sh make -C sim test-asan -j            # 开启 AddressSanitizer 与 UBSan 运行单元测试
tools/env.sh make -C sim test-ui                 # 模拟器场景测试，截图输出至 build/host/shots/
tools/idf.sh build                               # 编译固件
tools/idf.sh flash                               # 烧录固件（保留 NVS 中的设置与 Wi-Fi 密码）
tools/env.sh python tests/board/test_board.py    # 板上端到端测试
```

字体、图标、内置图片与排序表等生成产物已提交在仓库中，日常构建无需额外依赖；需要重新生成时可运行对应的 `tools/gen_*.py`。

## 版本发布

`CMakeLists.txt` 中的 `PROJECT_VER` 为固件版本号。推送同名标签（如 `v1.0.0`）后，CI 会构建并发布由 `tools/package_release.py` 打包的文件，其中包括设备检查更新时读取的 `latest.json` 清单。

## 许可与致谢

代码基于 [MIT 协议](LICENSE)开源。字体、图标、内置画作及第三方组件的许可说明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

界面沿用 iOS 的交互习惯，未使用任何 Apple 图形、字体或商标。本项目与 Apple、微雪（Waveshare）及小智（XiaoZhi）均无隶属关系。
