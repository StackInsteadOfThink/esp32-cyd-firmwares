# ESP32-CYD Firmwares

针对 **ESP32-2432S028R (CYD / Sunton 2.8")** 板子的两套固件，实测芯片 **ESP32-D0WD-V3**（经典双核 240MHz，4MB Flash，CH340 串口）。

## 固件目录

| 目录 | 功能 | 默认入口 |
| --- | --- | --- |
| [`sd-card-reader/`](sd-card-reader/) | 第二版：SD 卡网络读卡器（网页文件管理 + WebDAV 挂盘） | `http://192.168.5.1` |
| [`hotspot-sd-combo/`](hotspot-sd-combo/) | 第三版：WiFi 中继（STA+AP+NAPT）+ SD 读卡器二合一 | `http://192.168.3.1` |

每个目录内均含：烧录用的四个固件 bin、PlatformIO 源码、esptool 刷写脚本、Windows WebDAV 挂载脚本和中文 README。

## 硬件接线（SD 卡槽，VSPI，板载无需飞线）

| 信号 | GPIO |
| --- | --- |
| SCK | 18 |
| MISO | 19 |
| MOSI | 23 |
| CS | 5 |

SPI 时钟 4 MHz（信号不稳可在源码 `config.h` 里再降）。

> 注意：SD 总线必须用 **VSPI（主机 3）**；FSPI(1) 是内部 Flash 占用总线，误用会触发看门狗反复复位。

## 自行编译（PlatformIO）

- 开发板：`esp32dev`（ESP32 经典双核）
- 依赖库：`greiman/SdFat`
- 串口：`COM3`，监视器波特率 `115200`

## 烧录

每个目录的 `刷写工具/flash_esptool.bat` 已写好四个镜像地址：

```
0x10000 firmware.bin
0x8000   partitions.bin
0x1000   bootloader.bin
0xe000   boot_app0.bin
```

先 `pip install esptool`，再运行脚本即可。

## 限制说明

- 这是经典 ESP32，无 USB 设备控制器，不能枚举成 USB U 盘；本系列走网络（热点 + Web / WebDAV）。
- 经网页 / WebDAV 传输受板子内存和无线速率限制，超大文件建议分批、近距离操作。
- 删除目录需先清空；格式化不可恢复。

---

Author: StackInsteadOfThink · fevergames365@outlook.com
