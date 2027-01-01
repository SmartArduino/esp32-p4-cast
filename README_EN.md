[中文](README.md) | English

# P4 Cast

**Turns an ESP32-P4 board into a 5-inch wireless display.** Mirror an Android phone, share a computer's screen, show a photo from any phone, or play music over AirPlay and DLNA. Everything stays on your own network, with no account and no server.

<p align="center"><img src="docs/home-en.png" width="210" alt="Idle screen with the name, a QR code, the address and four ways to cast"> <img src="docs/music.png" width="210" alt="Music screen with cover, title, progress and volume"> <img src="docs/casting.png" width="210" alt="Menu that a tap on the picture brings up"> <img src="docs/settings-en.png" width="210" alt="Settings: name, picture size, landscape direction, volume, language"></p>
<p align="center"><sub>Rendered on a PC by the firmware's own UI code with sample data, not photos of the device. The screen language can be Chinese or English.</sub></p>

> **Status:** builds with ESP-IDF v5.5.3. The mirroring protocol, DLNA, H.264 decoding, the web page and the touch screen have automated tests on a PC. **It has not run on a board yet: picture, sound, Wi-Fi, AirPlay and real phones are untested, and the frame rates below are estimates.** Treat it as test firmware and please [report](../../issues) what you find.

**Board site:** [flash this firmware from the browser (beta)](https://p4a.doit.am/en/flash/?app=cast) · [project page](https://p4a.doit.am/en/apps/cast/) · [wiring and tutorials](https://p4a.doit.am/en/docs/)

## How to cast

The board has to be on the same network as the phone or computer. On first start, tap Choose network on the screen. 2.4 and 5 GHz both work, 5 GHz is better for video.

| What | How | To install |
| --- | --- | --- |
| **Android phone screen** | Open PureCast Sender and pick the name on the screen, `P4 Cast XXXX` | [PureCast Sender](https://github.com/bjzhou/PureCast/releases), a third-party app, see [below](#purecast) |
| **Computer screen** | Open the address on the screen in a browser, press Share screen and pick a window, a tab or the whole screen | nothing |
| **Photos** | Scan the QR code with a phone and pick one | nothing, works on iPhone and Android |
| **Music from iPhone, iPad, Mac** | Pick `P4 Cast XXXX` in the AirPlay list | nothing |
| **Music apps and NAS** | Pick `P4 Cast XXXX` in any app with DLNA / UPnP | the app you have |

Whoever comes last takes over. Tap the picture for a menu: back to the picture, turn landscape around, end.

<p align="center"><img src="docs/page.png" width="420" alt="The web page with buttons for sharing a screen and choosing a photo"></p>

**When you share a computer's screen, the browser first warns about the certificate.** Browsers only allow it on HTTPS pages, and a board can only sign a certificate for itself. Choose Advanced, then Continue. Each board makes its own certificate on first start. A script does the same without the warning:

```sh
pip install mss pillow
python tools/cast_screen.py          # finds the board, or give it the address
```

## Features

| Feature | How |
| --- | --- |
| **H.264 mirroring** | Baseline streams go to Espressif's dual-core software decoder. Main and High go to OpenH264, sped up with the ESP32-P4's vector instructions |
| **JPEG casting** | Computers and photos send JPEG, decoded in hardware |
| **Scaling, turning, colours** | All done by the pixel accelerator (PPA), with three buffers and no tearing |
| **Landscape turned by 90°** | Fills the upright screen. The direction is a setting |
| **DLNA music and photos** | MP3, AAC, M4A, FLAC, WAV, with seeking in MP3 and AAC. JPEG photos are set upright from their EXIF data |
| **AirPlay 1 audio** | Title, artist, cover, progress and volume follow the phone |
| **Touch screen** | Chinese and English. Choose Wi-Fi and the name right there |
| **2.4 and 5 GHz Wi-Fi** | The ESPP4-A module has dual-band Wi-Fi 6 built in |

Estimated frame rates, not measured. The Baseline figure is derived from the speed Espressif publishes for its decoder, the others are cautious guesses:

| Source | Picture | Estimate |
| --- | --- | --- |
| Phone, H.264 Baseline | 384 × 853 | 20–30 per second |
| Phone, H.264 Main or High | 384 × 853 | 5–10 per second |
| Computer, JPEG | 848 × 480 | 10–25 per second, depending on Wi-Fi |

The phone's encoder decides on the profile. If it stutters, choose "320 fast" in the settings. The real rate and the decoder in use are printed on the serial port every five seconds. Reports are welcome.

## What it cannot do

| Feature | Why |
| --- | --- |
| iPhone screen mirroring | That is AirPlay 2 mirroring, which is encrypted and has no licensed open implementation |
| The cast button in video apps | They send 1080p video. The ESP32-P4 has no H.264 hardware decoder and software is too slow. The screen says so, mirror the phone instead |
| Win+K and the phone's built-in wireless display | That is Miracast, which needs Wi-Fi Direct. The wireless driver does not offer it |
| H.265, WebP and HEIC over DLNA | No decoder. Photos through the web page are decoded by the phone's browser |
| Sound of a mirrored phone | The protocol leaves it to the phone's own Bluetooth |

## Hardware

- **ESPP4-A dev board** (ESP32-P4 DevKit v1.1) with its 5-inch MIPI-DSI touch screen
- A small speaker on the speaker connector, for music only (mono)
- USB-C cable

Buy: [Doiting store](https://www.doiting.com/product/esp32-p4-development-board-with-espp4-a-module-dual-core-risc-v-dual-band-wi-fi-6-bluetooth-5-4-mipi/) (international) · [Taobao](https://item.taobao.com/item.htm?id=1095988190697) (China).

Other ESP32-P4 boards need changes to `main/board.c` and the board definition. The vector routines for OpenH264 are only used on chip revision 3.x.

## Install

**Flash a release:** download the package from [Releases](../../releases) and follow [the instructions](docs/FLASH.md#english).

**Build it yourself** with ESP-IDF v5.5 (v5.5.3 is used here), in an ESP-IDF terminal:

```sh
git clone --recursive https://github.com/SmartArduino/esp32-p4-cast
cd esp32-p4-cast
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Chip revision 3.x needs esptool 4.12.0 or newer (`pip install -U esptool`). Flashing overwrites the firmware on the board. The instructions show how to back it up first.

## Security

- **There is no password. Anyone on the same network can cast.** Use it on networks you trust and do not forward its ports to the internet.
- Mirroring and AirPlay use their own protocols, and mirrored pictures are not encrypted on the network. Sharing from a computer through the HTTPS page is encrypted, but a self-signed certificate does not stop a determined man in the middle.
- Other web sites cannot use your browser to put something on the screen. The board refuses them.

## Code

| Place | Content |
| --- | --- |
| `main/mirror_proto.c`, `main/mirror_server.c` | Phone mirroring protocol |
| `main/h264.c`, `components/openh264` | Choice of decoder, OpenH264's decoder part and its vector routines |
| `main/screen.c`, `main/fit.c`, `main/yuv.c` | Scaling, turning, page flipping |
| `main/dlna_core.c`, `main/dlna_server.c`, `main/player.c` | DLNA renderer and player |
| `main/airplay.c`, `components/raop` | AirPlay |
| `main/browser.c`, `web/index.html` | The web page |
| `main/stage.c` | Who has the screen and the speaker, and how the next one takes over |
| `main/ui.c` | Touch screen (LVGL) |
| `tools/` | Script for computers and the protocol in Python |

## Tests

```sh
bash test/run.sh core network decoder          # Linux or WSL
bash test/preview.sh                           # the touch screen, after one build
CHROME=/usr/bin/google-chrome node test/test_page.mjs
```

`network` runs the same C code on a PC against a simulated phone, a computer and a DLNA client (async_upnp_client). `decoder` compares every picture of three samples byte by byte with FFmpeg.

## PureCast

Phone mirroring follows the [LAN mirror protocol](https://github.com/bjzhou/PureCast/blob/master/docs/lan-mirror-protocol.md) published by the author of [PureCast](https://github.com/bjzhou/PureCast), a cast receiver for Android TV. Thanks for describing it so clearly. This project is a new receiver for the ESP32-P4 written from that description. **It contains no PureCast code** and is not an official PureCast project.

PureCast Sender is the author's Android app under CC BY-NC-SA 4.0. Ask the author before commercial use. The protocol is open, so you can also write your own sender, starting from `tools/mcst.py`.

## Related projects

- [ESPP4-A](https://github.com/SmartArduino/ESPP4-A): board documents, drivers and examples
- [PXA](https://github.com/SmartArduino/pxa-workspace): an app system for ESP32 devices, [pxa.doit.am](https://pxa.doit.am)
- [esp32-p4-music-player](https://github.com/SmartArduino/esp32-p4-music-player): touch screen music terminal
- [esp32-p4-live-voice](https://github.com/SmartArduino/esp32-p4-live-voice): live conversations with OpenAI's voice models
- [xiaozhi-esp32-p4-a](https://github.com/SmartArduino/xiaozhi-esp32-p4-a): XiaoZhi AI voice assistant
- [esp32-p4-mijia-panel](https://github.com/SmartArduino/esp32-p4-mijia-panel): Mi Home wall panel
- [esp32-p4-matter-panel](https://github.com/SmartArduino/esp32-p4-matter-panel): Matter controller with a touch screen: scan a device's QR code with the camera, then control lights, blinds, climate, locks and sensors over the local network
- [esp32-p4-home-hub](https://github.com/SmartArduino/esp32-p4-home-hub): small smart home hub
- [esp32-p4-ha-panel](https://github.com/SmartArduino/esp32-p4-ha-panel): Home Assistant panel with camera streaming
- [esp32-p4-airscope](https://github.com/SmartArduino/esp32-p4-airscope): dual-band Wi-Fi analyzer and BLE scanner
- [tessera-deck](https://github.com/SmartArduino/tessera-deck/tree/espp4-a): touch shortcut panel for a computer
- [awesome-esp32-p4](https://github.com/SmartArduino/awesome-esp32-p4): list of ESP32-P4 projects

## License

Apache-2.0. Third-party parts are listed in [NOTICE](NOTICE). H.264 is covered by patents in some countries, check before you sell a product. AirPlay and iPhone are trademarks of Apple Inc. This project is not affiliated with Apple and not certified by it.
