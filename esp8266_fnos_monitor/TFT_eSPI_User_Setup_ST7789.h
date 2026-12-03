/*
 * TFT_eSPI 配置模板（ST7789，240x240，ESP8266 NodeMCU，无 CS）
 *
 * 用法：
 * 1. Arduino IDE → 库管理器装好 TFT_eSPI (Bodmer)
 * 2. 找到库目录下的 User_Setup.h（Windows 一般在
 *    C:\Users\你用户名\Documents\Arduino\libraries\TFT_eSPI\User_Setup.h）
 * 3. 用本文件内容整体替换 User_Setup.h，保存后重启 IDE
 *
 * 若你的屏背面丝印是 GC9A01：把下面 #define ST7789_DRIVER 一行
 * 换成 #define GC9A01_DRIVER，其余不变。
 */

#define USER_SETUP_ID 101

// ===== 驱动芯片（二选一）=====
#define ST7789_DRIVER
//#define GC9A01_DRIVER

#define TFT_WIDTH  240
#define TFT_HEIGHT 240

// ===== SPI 引脚（GPIO 编号，对应 NodeMCU 丝印）=====
#define TFT_MOSI 13   // D7  → 屏幕 SDA
#define TFT_SCLK 14   // D5  → 屏幕 SCL
#define TFT_CS   -1   // 模块无 CS，内部接地
#define TFT_DC   0    // D3  → 屏幕 DC
#define TFT_RST  2    // D4  → 屏幕 RES
#define TFT_BL   -1   // 背光接 3.3V 常亮填 -1；若接 D8(GPIO15) 填 15

#define TFT_BACKLIGHT_ON HIGH

// 若画面红蓝颠倒，取消下一行注释
//#define TFT_RGB_ORDER TFT_BGR
// 若画面反色（白底变黑底），取消下一行注释
//#define TFT_INVERSION_ON

// ===== 字库（固件用到 Font2 / Font4）=====
#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4

#define SPI_FREQUENCY  20000000
