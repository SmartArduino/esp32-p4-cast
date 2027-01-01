# P4 投屏 / P4 Cast 0.1.0 测试固件 / test firmware

[中文](#中文) · [English](#english)

## 中文

用于 SmartArduino ESPP4-A DevKit v1.1、5 英寸 ST7102 / ST7123 兼容触控、16 MB Flash。目标 ESP32-P4 芯片版本 v3.1 至 v3.99。**未经实板验证。** 只适用于这块开发板，不要刷到别的板子上。

烧录会更换引导、分区表和应用。板上已有 PXA、小智等系统时，先备份原固件，核对模组、芯片版本和串口。以下命令使用 ESP-IDF 5.5.3 环境中的 esptool（4.12.0 或更高）。在解压目录打开终端，把 COMxx 换成 UART-DEBUG 口的实际串口。

备份原固件（16 MB，约需几分钟）：

```powershell
python -m esptool --chip esp32p4 --port COMxx --baud 460800 read_flash 0 0x1000000 backup.bin
```

烧录：

```powershell
python -m esptool --chip esp32p4 --port COMxx chip_id
python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash "@flash_args"
```

必须保持压缩包原目录结构。参数为 DIO、80 MHz、16 MB，不需要全片擦除。

| 偏移量 | 文件 |
| --- | --- |
| 0x2000 | bootloader/bootloader.bin |
| 0x9000 | partition_table/partition-table.bin |
| 0x10000 | cast.bin |

恢复原固件：

```powershell
python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash 0 backup.bin
```

第一次开机后点“选择网络”连 Wi-Fi，屏幕会显示二维码、地址和投屏方法。

遇到问题请带上串口日志到 <https://github.com/SmartArduino/esp32-p4-cast/issues> 反馈。日志里有 Wi-Fi 名称和局域网地址，没有密码，介意的话发之前改掉。

## English

For the SmartArduino ESPP4-A DevKit v1.1 with the 5-inch ST7102 / ST7123 compatible touch screen and 16 MB flash, ESP32-P4 chip revision v3.1 to v3.99. **Not yet tested on hardware.** Do not flash it to any other board.

Flashing replaces the bootloader, the partition table and the application. Back up what is on the board first if you want it back. The commands need esptool 4.12.0 or newer. Run them in the unpacked folder, with the port of the UART-DEBUG connector in place of COMxx.

```sh
python -m esptool --chip esp32p4 --port COMxx --baud 460800 read_flash 0 0x1000000 backup.bin
python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash "@flash_args"
```

To go back: `python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash 0 backup.bin`

On first start tap 选择网络 and join your Wi-Fi. The screen then shows a QR code, its address and how to cast. English can be chosen in the settings (gear at the top right).

Please report problems with the serial log at <https://github.com/SmartArduino/esp32-p4-cast/issues>. The log contains the Wi-Fi name and the local address, but no password.
