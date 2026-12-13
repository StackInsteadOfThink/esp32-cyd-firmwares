#pragma once

/* ===================== 串口 ===================== */
#define SERIAL_BAUD        115200

/* ===================== SD 卡引脚 (VSPI / CYD 2432S028R) ===================== */
#define SD_PIN_SCK        18
#define SD_PIN_MISO       19
#define SD_PIN_MOSI       23
#define SD_PIN_CS         5
#define SD_SCK_MHZ_VAL    4           // SPI 时钟，不稳可降到 4

/* ===================== AP 热点（设备直连） ===================== */
#define AP_SSID            "ESP32-SD-Reader"
#define AP_PASS            ""          // 留空 = 开放热点；要加密就填 8 位以上密码
#define AP_IP_OCT1        192
#define AP_IP_OCT2        168
#define AP_IP_OCT3        5
#define AP_IP_OCT4        1
#define AP_GATEWAY_OCT1   192
#define AP_GATEWAY_OCT2   168
#define AP_GATEWAY_OCT3   5
#define AP_GATEWAY_OCT4   1
#define AP_SUBNET          255, 255, 255, 0

/* ===================== WebDAV ===================== */
#define WEBDAV_PREFIX      "/webdav"

/* ===================== 缓冲 ===================== */
#define TRANSFER_BUF_SIZE  512
