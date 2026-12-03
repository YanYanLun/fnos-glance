/*
 * TFT_eSPI 配置 —— ESP32-S3-N16R8 + ST7789 240x240
 *
 * 用法：
 * 1. 库管理器装好 TFT_eSPI (Bodmer)
 * 2. 打开 C:\Users\<你的用户名>\Documents\Arduino\libraries\TFT_eSPI\User_Setup.h
 * 3. 用本文件内容整体替换，保存后重启 Arduino IDE（必须重启，否则不生效）
 *
 * 若屏幕背面丝印是 GC9A01：把 #define ST7789_DRIVER 换成 #define GC9A01_DRIVER
 */

#define USER_SETUP_ID 102

// ===== 驱动芯片（二选一）=====
#define ST7789_DRIVER
//#define GC9A01_DRIVER

#define TFT_WIDTH  240
#define TFT_HEIGHT 240

// ===== ESP32-S3 引脚（对应 GPIO 扩展板丝印）=====
// 用的是 S3 的 FSPI(SPI2) 默认脚，走硬件直连，比任意映射快
#define TFT_MOSI 11   // IO11 -> 屏 SDA
#define TFT_SCLK 12   // IO12 -> 屏 SCL
#define TFT_CS   10   // IO10 -> 屏 CS（屏上没有 CS 线就改成 -1）
#define TFT_DC    9   // IO9  -> 屏 DC
#define TFT_RST  14   // IO14 -> 屏 RES
#define TFT_BL   -1   // 背光直接接 3V3 常亮，填 -1

#define TFT_BACKLIGHT_ON HIGH

// 画面红蓝颠倒时取消注释
//#define TFT_RGB_ORDER TFT_BGR
// 画面反色（白底变黑底）时取消注释
//#define TFT_INVERSION_ON

// ===== 固件用到的字库 =====
#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4

// S3 带 PSRAM，SPI 可以跑满速；花屏就降到 27000000
#define SPI_FREQUENCY       40000000
#define SPI_READ_FREQUENCY  20000000