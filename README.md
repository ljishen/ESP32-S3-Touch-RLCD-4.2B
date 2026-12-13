# ESP32-S3-Touch-RLCD-4.2B

[English](README_EN.md)

给微雪 ESP32-S3-Touch-RLCD-4.2B 写的一套触摸系统：400 × 300 的黑白反射屏上，一个结构和手感都接近 iOS 的桌面摆件。渲染器、控件、系统外壳、服务和应用都是为这块屏从头写的，没有用 LVGL。

| | | |
|---|---|---|
| ![待机](docs/images/standby.png) | ![主屏幕](docs/images/home.png) | ![控制中心](docs/images/control_center.png) |
| ![天气](docs/images/weather.png) | ![计时器](docs/images/timer.png) | ![日历](docs/images/calendar.png) |
| ![音乐](docs/images/music.png) | ![照片](docs/images/photos.png) | ![助理](docs/images/assistant.png) |
| ![设置](docs/images/settings.png) | ![家居](docs/images/home_climate.png) | ![待机指针表盘](docs/images/standby_analog.png) |

上面的图由模拟器生成，和屏幕上的像素一致。

## 功能

- **待机**：三页横滑。小组件页（时间、天气、室内温湿度）、时钟页（数字、指针、日期农历三种表盘，上下滑切换）、照片页。
- **主屏幕**：图标网格和程序坞，日历和时钟图标是活的。应用从图标放大打开，底部上滑回主屏幕，左缘右滑返回。
- **控制中心**：右上角下拉。无线局域网、勿扰、深色、低电量、音量、正在播放、计时器和闹钟。
- **应用**：时钟（闹钟、秒表、计时器）、日历（农历、节气、节日）、天气（Open-Meteo，逐小时、7 天、空气质量）、照片（内置和存储卡）、音乐（存储卡 MP3 和网络电台：央广、国际台、AsiaFM 等）、家居（室内温湿度和历史曲线）、计算器、商店（安装、更新和删除签名目录里的应用）、设置。
- **助理**：小智语音助理，长按侧键、按住底部横条或说“你好小智”唤起，浮在当前画面上。
- **系统**：横幅通知、状态栏里的实时活动、响铃界面、深色外观、中英文切换、首次开机引导、联网更新（双分区，失败自动回滚）。

设计规范见 [docs/DESIGN.md](docs/DESIGN.md)，代码结构见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)。

## 安装

从 [Releases](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/releases) 下载 `*_usb.zip`，解压后用 USB 连接开发板，在解压目录里运行：

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash @flash_args
```

之后的版本在“设置 → 通用 → 软件更新”里安装。

存储卡是可选的：MP3 放在 `/music`，JPEG 和 PNG 图片放在 `/photos`。

## 操作

| 动作 | 效果 |
|---|---|
| 底部上滑 | 回主屏幕；在主屏幕上是回待机 |
| 左缘右滑 | 返回 |
| 右上角下拉 | 控制中心 |
| 按住底部的横条 | 助理 |
| BOOT 键 | 主屏幕 |
| KEY 键 | 短按：待机或唤醒；长按：助理 |

## 开发

除 `main/platform/esp32` 之外的代码都是可移植的 C++20，也能编译成 Linux 上的无界面模拟器；界面开发和测试都在模拟器里完成。

编译和测试统一在 `espressif/idf:v5.5.3` 容器里进行（Ubuntu 24.04、g++ 13、Python 3.12、ESP-IDF v5.5.3），本机只需要 Docker，CI 用的也是这个镜像。`tools/env.sh` 在容器里运行任意命令，`tools/idf.sh` 运行 `idf.py`：

```sh
tools/env.sh make -C sim test -j       # 单元测试
tools/env.sh make -C sim test-asan -j  # 同上，开 AddressSanitizer 和 UBSan
tools/env.sh make -C sim test-ui       # 模拟器场景测试，截图写到 build/host/shots/
tools/idf.sh build                     # 固件
tools/idf.sh flash
tools/env.sh python tests/board/test_board.py   # 板上端到端测试
```

`flash` 不会改动 NVS，设备上的设置和无线局域网密码会保留。

设备和模拟器使用同一套调试控制台（USB 串口或标准输入）：截图、注入触摸、读取状态。`tools/board.py` 和 `tools/simctl.py` 提供相同的 Python 接口，命令列表在 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)。

字体、图标和内置图片由 `tools/gen_fonts.py`、`tools/gen_icons.py`、`tools/gen_photos.py` 生成，生成结果已提交，普通构建不需要这些工具的依赖。

## 发布

`CMakeLists.txt` 里的 `PROJECT_VER` 是版本号。推送同名标签（如 `v1.0.0`）后，CI 会构建固件并发布 `tools/package_release.py` 打包的文件，其中的 `latest.json` 是设备检查更新时读取的清单。

## 许可

代码以 [MIT 许可](LICENSE) 发布。字体、图标、图片和第三方组件的许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

界面沿用 iOS 的交互习惯，没有使用 Apple 的图形、字体或商标；本项目和 Apple、微雪、小智均无隶属关系。
