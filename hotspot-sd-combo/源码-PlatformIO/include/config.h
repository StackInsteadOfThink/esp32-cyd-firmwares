#pragma once

/* ===================== 串口 ===================== */
#define SERIAL_BAUD        115200

/* ===================== SD 卡引脚 (VSPI / CYD 2432S028R) ===================== */
#define SD_PIN_SCK        18
#define SD_PIN_MISO       19
#define SD_PIN_MOSI       23
#define SD_PIN_CS         5
#define SD_SCK_MHZ_VAL    4           // SPI 时钟，不稳可再降

/* ===================== AP 热点（设备直连，固定网关） ===================== */
#define DEFAULT_AP_SSID   "ESP32-Hotspot"
#define DEFAULT_AP_PASS   ""          // 留空 = 开放热点；要加密就填 8 位以上密码
#define AP_IP_OCT1        192
#define AP_IP_OCT2        168
#define AP_IP_OCT3        3
#define AP_IP_OCT4        1
#define AP_GATEWAY_OCT1   192
#define AP_GATEWAY_OCT2   168
#define AP_GATEWAY_OCT3   3
#define AP_GATEWAY_OCT4   1
#define AP_SUBNET          255, 255, 255, 0

/* ===================== 中继行为参数 ===================== */
#define STA_RECONNECT_MS    10000     // 上游断线后重连间隔（毫秒）
#define STATUS_REFRESH_MS   5000      // 串口状态刷新间隔

/* ===================== NVS 持久化 ===================== */
#define NVS_NAMESPACE       "cfg"

/* ===================== WebDAV ===================== */
#define WEBDAV_PREFIX      "/webdav"

/* ===================== 缓冲 ===================== */
#define TRANSFER_BUF_SIZE  512
