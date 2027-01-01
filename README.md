中文 | [English](README_EN.md)

# P4 投屏（ESP32-P4 Cast）

**把一块 ESP32-P4 开发板变成 5 寸的无线投屏接收器。** 安卓手机镜像、电脑屏幕、手机里的照片、iPhone 隔空播放的音乐、带 DLNA 的音乐 App，都能直接投过来。全部走局域网，不需要账号和服务器。

<p align="center"><img src="docs/home.png" width="210" alt="待机画面：设备名、二维码、地址和四种投屏方法"> <img src="docs/music.png" width="210" alt="隔空播放的音乐画面：封面、歌名、进度和音量"> <img src="docs/casting.png" width="210" alt="投屏时点一下屏幕出现的菜单"> <img src="docs/settings.png" width="210" alt="设置画面：名字、画面大小、横屏方向、音量、语言"></p>
<p align="center"><sub>界面程序在电脑上的渲染结果，歌曲和封面是演示数据，不是真机照片。</sub></p>

> **状态：** ESP-IDF v5.5.3 下编译通过。投屏协议、DLNA、H.264 解码、网页和界面都有电脑上的自动测试。**还没有在开发板上运行过：画面、声音、Wi-Fi、隔空播放、真实手机都没有实机验证，下面的帧率是估计值。** 请当作测试固件，问题请提 [issue](../../issues)。

**开发板资料站：** [网页烧录这个固件（测试版）](https://p4a.doit.am/flash/?app=cast) · [项目介绍](https://p4a.doit.am/apps/cast/) · [接线和上手教程](https://p4a.doit.am/docs/)

## 怎么投

开发板和手机、电脑要在同一个局域网。第一次开机在屏幕上点“选择网络”连 Wi-Fi，2.4G 和 5G 都可以，投屏建议用 5G。

| 投什么 | 怎么做 | 需要装什么 |
| --- | --- | --- |
| **安卓手机的屏幕** | 打开 PureCast Sender，选屏幕上显示的名字 `P4 Cast XXXX` | [PureCast Sender](https://github.com/bjzhou/PureCast/releases)（第三方 App，见[下文](#和-purecast-的关系)） |
| **电脑的屏幕** | 浏览器打开屏幕上的地址，点“共享屏幕”，选一个窗口、标签页或整个屏幕 | 不用装 |
| **照片** | 手机扫屏幕上的二维码，挑一张 | 不用装，iPhone 和安卓都行 |
| **iPhone、iPad、Mac 的音乐** | 隔空播放列表里选 `P4 Cast XXXX` | 不用装 |
| **音乐 App 和 NAS 里的歌** | 在支持 DLNA / UPnP 的 App 里选 `P4 Cast XXXX` | 已有的 App |

后来的自动顶掉先来的。投屏时点一下屏幕会出现菜单，可以回到画面、把横屏画面掉个头、结束投屏。

<p align="center"><img src="docs/page.png" width="420" alt="投屏网页：共享电脑屏幕和选照片两个按钮"></p>

**电脑共享屏幕时，浏览器会先警告证书不受信任。** 浏览器只允许 HTTPS 页面共享屏幕，开发板只能自己给自己签一张证书。点“高级”，再点“继续前往”就行。证书在第一次开机时生成，每块板不一样。不想看到警告，也可以用脚本，效果相同：

```sh
pip install mss pillow
python tools/cast_screen.py          # 自动寻找开发板，也可以在后面写上地址
```

## 功能

| 功能 | 做法 |
| --- | --- |
| **H.264 镜像** | 基线档用乐鑫的双核软件解码器，主档和高档自动换成 OpenH264，用 ESP32-P4 的向量指令加速 |
| **JPEG 投屏** | 电脑和照片走 JPEG，硬件解码 |
| **缩放、旋转、转色** | 全部由芯片的像素加速器（PPA）完成，三缓冲翻页，不撕裂 |
| **横屏画面自动转 90°** | 铺满竖屏，方向可以在设置里改 |
| **DLNA 音乐和照片** | MP3、AAC、M4A、FLAC、WAV；MP3 和 AAC 可以拖进度。JPEG 照片按 EXIF 方向摆正 |
| **AirPlay 1 音频** | 歌名、歌手、封面、进度、音量同步 |
| **触摸界面** | 中文和英文，屏幕上就能选 Wi-Fi、改名字 |
| **2.4 GHz 和 5 GHz Wi-Fi** | ESPP4-A 模组自带双频 Wi-Fi 6 |

估计的帧率（没有实测，基线档按乐鑫公布的解码速度推算，其余是保守估计）：

| 来源 | 画面 | 估计 |
| --- | --- | --- |
| 手机，H.264 基线档 | 384 × 853 | 20–30 帧/秒 |
| 手机，H.264 主档 / 高档 | 384 × 853 | 5–10 帧/秒 |
| 电脑，JPEG | 848 × 480 | 10–25 帧/秒，取决于 Wi-Fi |

用哪一档由手机的编码器决定。画面卡就在设置里选“320 流畅”。实际的帧率和用的是哪个解码器，每 5 秒会打印在串口日志里，欢迎把结果发到 issue。

## 做不到的和原因

| 功能 | 原因 |
| --- | --- |
| iPhone 屏幕镜像 | 要用 AirPlay 2 的镜像协议，画面加密，没有公开授权的实现 |
| 爱奇艺、哔哩哔哩等 App 里的投屏 | 投过来的是 1080p 视频，ESP32-P4 没有 H.264 硬件解码，软件解不动。会在屏幕上提示，可以改用手机镜像 |
| Windows 的“投影”（Win+K）、手机自带的无线显示 | 用的是 Miracast，需要 Wi-Fi Direct，目前的无线驱动没有提供 |
| H.265、WebP / HEIC 照片的 DLNA 投放 | 没有解码器。网页投照片不受影响，格式由手机的浏览器处理 |
| 镜像时的手机声音 | 协议里声音走手机自己的蓝牙，不从开发板出 |

## 硬件

- **ESPP4-A 开发板**（ESP32-P4 DevKit v1.1）和配套 5 寸 MIPI-DSI 触摸屏
- 一只小喇叭，接在板上的喇叭接口（听音乐才需要，单声道）
- USB-C 线

购买：[淘宝](https://item.taobao.com/item.htm?id=1095988190697)（国内）· [Doiting store](https://www.doiting.com/product/esp32-p4-development-board-with-espp4-a-module-dual-core-risc-v-dual-band-wi-fi-6-bluetooth-5-4-mipi/)（海外）。

其他 ESP32-P4 板卡需要自己改 `main/board.c` 和板级定义。OpenH264 的向量加速只在 v3.x 芯片上启用。

## 安装

**直接烧录：** 从 [Releases](../../releases) 下载固件包，按 [烧录说明](docs/FLASH.md) 操作。

**自己编译：** 需要 ESP-IDF v5.5（这里用 v5.5.3）。在 ESP-IDF 的终端里：

```sh
git clone --recursive https://github.com/SmartArduino/esp32-p4-cast
cd esp32-p4-cast
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

ESP32-P4 v3.x 芯片烧录需要 esptool 4.12.0 或更高版本（`pip install -U esptool`）。烧录会覆盖板上原有固件，要保留的话先按烧录说明备份。

## 安全

- **没有密码，同一个局域网里的任何人都能投。** 只在信得过的网络里用，不要把端口映射到公网。
- 手机镜像和隔空播放按各自的协议传输，镜像画面在局域网里没有加密。电脑走 HTTPS 页面投屏时有加密，但证书是自签的，防不住有意的中间人。
- 别的网站不能借你的浏览器往屏幕上发东西，网页接口会拒绝它们。

## 代码结构

| 位置 | 内容 |
| --- | --- |
| `main/mirror_proto.c`、`main/mirror_server.c` | 手机镜像协议 |
| `main/h264.c`、`components/openh264` | 选解码器，OpenH264 解码部分和向量加速 |
| `main/screen.c`、`main/fit.c`、`main/yuv.c` | 画面缩放、旋转、翻页 |
| `main/dlna_core.c`、`main/dlna_server.c`、`main/player.c` | DLNA 渲染器和播放器 |
| `main/airplay.c`、`components/raop` | 隔空播放 |
| `main/browser.c`、`web/index.html` | 投屏网页 |
| `main/stage.c` | 谁在用屏幕和喇叭，后来的怎么顶掉先来的 |
| `main/ui.c` | 界面（LVGL） |
| `tools/` | 电脑投屏脚本和协议的 Python 实现 |

## 测试

```sh
bash test/run.sh core network decoder          # Linux 或 WSL
bash test/preview.sh                           # 界面渲染和模拟点击，先完成一次编译
CHROME=/usr/bin/google-chrome node test/test_page.mjs
```

`network` 让同一份 C 代码在电脑上跑起来，再用模拟的手机、电脑和 DLNA 客户端（async_upnp_client）去连；`decoder` 把三段样片的每一帧和 FFmpeg 的结果逐字节比较。

## 和 PureCast 的关系

手机镜像用的是 [PureCast](https://github.com/bjzhou/PureCast) 作者公开的[局域网镜像协议](https://github.com/bjzhou/PureCast/blob/master/docs/lan-mirror-protocol.md)，感谢作者把协议写得这么清楚。PureCast 是安卓电视上的投屏接收端，这个项目按协议文档重新写了一个跑在 ESP32-P4 上的接收端，**没有使用 PureCast 的代码**，也不是它的官方项目。

PureCast Sender 是 PureCast 作者的安卓 App，按 CC BY-NC-SA 4.0 许可发布，商业使用请先联系作者。协议是公开的，也可以照着 `tools/mcst.py` 写自己的发送端。

## 相关项目

- [ESPP4-A](https://github.com/SmartArduino/ESPP4-A)：开发板资料、驱动和示例
- [PXA](https://github.com/SmartArduino/pxa-workspace)：给 ESP32 设备用的应用系统，[pxa.doit.am](https://pxa.doit.am)
- [esp32-p4-music-player](https://github.com/SmartArduino/esp32-p4-music-player)：触摸屏音乐终端
- [esp32-p4-live-voice](https://github.com/SmartArduino/esp32-p4-live-voice)：OpenAI 实时语音对话
- [xiaozhi-esp32-p4-a](https://github.com/SmartArduino/xiaozhi-esp32-p4-a)：小智 AI 语音助手
- [esp32-p4-mijia-panel](https://github.com/SmartArduino/esp32-p4-mijia-panel)：米家中控屏
- [esp32-p4-matter-panel](https://github.com/SmartArduino/esp32-p4-matter-panel)：Matter 中控屏，用板上的摄像头扫码添加设备，在局域网内控制灯、窗帘、空调、门锁和传感器
- [esp32-p4-home-hub](https://github.com/SmartArduino/esp32-p4-home-hub)：精简版智能家居网关
- [esp32-p4-ha-panel](https://github.com/SmartArduino/esp32-p4-ha-panel)：Home Assistant 面板，带摄像头推流
- [esp32-p4-airscope](https://github.com/SmartArduino/esp32-p4-airscope)：双频 Wi-Fi 分析仪和 BLE 扫描
- [tessera-deck](https://github.com/SmartArduino/tessera-deck/tree/espp4-a)：电脑的触摸快捷键面板
- [awesome-esp32-p4](https://github.com/SmartArduino/awesome-esp32-p4)：ESP32-P4 项目列表

## 许可

本项目以 Apache-2.0 许可发布，第三方内容见 [NOTICE](NOTICE)。H.264 在一些国家有专利，做成产品销售前请自行确认。AirPlay、iPhone 是 Apple 的商标，本项目与 Apple 没有关联，也没有经过它的认证。
