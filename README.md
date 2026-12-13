# ESP32-CYD Firmwares

面向 **ESP32-2432S028R（CYD / Sunton 2.8"）** 的两套固件，经典 ESP32 双核、4MB Flash。

## 固件目录

| 目录 | 功能 | 默认入口 |
| --- | --- | --- |
| [`sd-card-reader/`](sd-card-reader/) | SD 卡网络读卡器：网页文件管理 + WebDAV 挂盘 | `http://192.168.5.1` |
| [`hotspot-sd-combo/`](hotspot-sd-combo/) | WiFi 中继（STA + AP + NAPT）与 SD 读卡器二合一 | `http://192.168.3.1` |

每个目录内均包含：烧录用的四个固件 bin、PlatformIO 源码、esptool 刷写脚本、Windows WebDAV 挂载脚本和中文说明。

## 硬件接线（板载 microSD 卡槽，VSPI，无需飞线）

| 信号 | GPIO |
| --- | --- |
| SCK | 18 |
| MISO | 19 |
| MOSI | 23 |
| CS | 5 |

SPI 时钟默认 4 MHz。

## 自行编译（PlatformIO）

- 开发板：`esp32dev`
- 依赖库：`greiman/SdFat`
- 串口监视器波特率：`115200`

## 烧录

每个目录的 `刷写工具/flash_esptool.bat` 已写好四个镜像地址：

```
0x10000 firmware.bin
0x8000   partitions.bin
0x1000   bootloader.bin
0xe000   boot_app0.bin
```

先 `pip install esptool`，按板子实际串口号修改脚本里的 `PORT`，再运行脚本。

## 说明与限制

- 经典 ESP32 没有 USB 设备控制器，不能枚举成 USB U 盘；本系列通过网络（热点 + 网页 / WebDAV）访问文件。
- 经网页 / WebDAV 传输受板子内存和无线速率限制，大文件建议近距离、分批操作。
- 删除目录需先清空目录内容；格式化不可恢复。

---

Author: StackInsteadOfThink · fevergames365@outlook.com
