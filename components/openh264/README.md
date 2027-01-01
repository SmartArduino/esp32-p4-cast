# OpenH264 decoder

Decoder and common C++ sources of [OpenH264](https://github.com/cisco/openh264) 2.7.0, commit `1bca62311e447fd9c39fc93de2c4b96cd5ce971c`,
BSD-2-Clause (see `LICENSE`). No encoder, no assembler. The copy comes from the
[PXA firmware](https://github.com/SmartArduino/pxa-workspace), which had already applied the thread fixes of
[tyan0/openh264](https://github.com/tyan0/openh264) (BSD-2-Clause).

Changed here:

| File | Change |
| --- | --- |
| `codec/common/inc/WelsThreadLib.h`, `codec/common/src/WelsThreadLib.cpp`, `codec/decoder/core/src/wels_decoder_thread.cpp` | ESP-IDF takes the macOS path: it has no unnamed semaphores and no sysctl |
| `codec/decoder/core/src/decoder_core.cpp` | `int` became `int32_t` in two definitions, they are different types in newlib |
| `codec/decoder/plus/src/welsDecoderExt.cpp` | every picture comes out at once in decoding order, so streams with B slices are not put in order |
| `codec/common/src/mc.cpp` | calls the vector routines in `pie/video_pie.S` on ESP32-P4 revision 3 |

`h264_full.*` is this project's C interface to it. `pie/video_pie.S` is Apache-2.0 and comes from the PXA firmware too.
H.264 is covered by patents in some countries. Cisco's patent licence only covers the binaries Cisco distributes, not this source.
