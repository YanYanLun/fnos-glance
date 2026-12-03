/*
 * fnOS NAS 监控大屏 —— ESP32-S3 版（暖白智能家居 UI + 网页背景图上传 + /shot 截屏）
 * 硬件：ESP32-S3-N16R8（16MB Flash / 8MB PSRAM）+ 240x240 SPI IPS（ST7789）
 *       插 ESP32_S3 GPIO Extension Board，屏幕与按键从扩展板排针引出
 *
 * 屏幕接线（扩展板丝印 -> 屏幕排针）：
 *   IO12 -> SCL     IO11 -> SDA     IO9  -> DC
 *   IO14 -> RES     IO10 -> CS      3V3  -> VCC / BLK
 *   GND  -> GND
 *
 * 按键接线（屏幕 K 脚 -> 扩展板，另一端共地）：
 *   K1 -> IO4   上翻页
 *   K2 -> IO5   短按下翻页 / 长按 1.5s 进配网
 *   K4 -> IO6   短按息屏/唤醒 / 长按 1.5s 进配网
 *
 * 编译选项（Arduino IDE，板子 ESP32S3 Dev Module）：
 *   Flash Size 16MB (128Mb) / PSRAM OPI PSRAM / Partition "Huge APP (3MB No OTA/1MB SPIFFS)"
 *   USB CDC On Boot: Enabled
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include <U8g2_for_TFT_eSPI.h>
#include <time.h>
#include <math.h>

// ==================== 默认兜底（可在配网页改，存 NVS）====================
const char* DEF_HOST      = "192.168.1.100";
const uint16_t DEF_PORT   = 5234;
const uint32_t REFRESH_MS = 10000;
const char* AP_SSID       = "FNOS-Monitor";
// ========================================================================

#define K1_PIN        4     // 扩展板 IO4  上翻页
#define K2_PIN        5     // 扩展板 IO5  短按下翻页 / 长按 1.5s 进配网
#define K4_PIN        6     // 扩展板 IO6  短按息屏/唤醒 / 长按 1.5s 进配网
#define KEY_LONG_MS   1500  // 长按进配网阈值（毫秒）

TFT_eSPI tft = TFT_eSPI();
TFT_eSPI* gfx = &tft;   // 通用绘图指针：正常显示指向 tft，网页截屏时临时指向离屏画布
U8g2_for_TFT_eSPI u8f;
WebServer server(80);
DNSServer dnsServer;
IPAddress apIP(192, 168, 4, 1);

// 字体定义（U8g2 内置，无需改动 User_Setup.h）
#define CN_FONT        u8g2_font_wqy16_t_gb2312a  // 中文 16px
#define FONT_CLOCK     u8g2_font_fub30_tr         // 顶部大时钟 30px 粗体
#define FONT_BOLD_14   u8g2_font_helvB14_tr       // 14px 粗体
#define FONT_BOLD_12   u8g2_font_helvB12_tr       // 12px 粗体

// ==================== 智能家居暖白配色（RGB565）====================
#define COL_BG          TFT_BLACK
#define COL_WHITE       TFT_WHITE
#define COL_GREY        0x7BEF
#define COL_BARBG       0x2945
#define COL_CYAN        0x3DEF
#define COL_RED         0xF800

// 暖米白家居底色与卡片色
#define SH_WALL_TOP     0xF79E   // 顶部浅暖白 #F6F3EE
#define SH_WALL_BOT     0xEF3C   // 墙面暖米灰 #ECE7E0
#define SH_BODY_BG      0xEF5D   // 下半部分浅米底 #EFECE6
#define SH_CARD         0xFFDF   // 卡片纯暖白 #FCFBF9
#define SH_CARD_BDR     0xE6FA   // 极浅暖灰描边 #E4DFD8
#define SH_AMBER        0xF5EC   // 暖琥珀金高亮 #F4BC62（CPU 卡片底色）
#define SH_AMBER_DARK   0xEC65   // 暖橙强调色（图标点缀）
#define SH_ICON_LINE    0x6B4D   // 极简线框图标颜色 #6E6A66
#define SH_TEXT_MAIN    0x2945   // 深炭灰主文字 #2A2A2A
#define SH_TEXT_SUB     0x6B4D   // 暖灰次文字 #6E6A66
#define SH_TEXT_MUTED   0x9CF3   // 浅灰辅助字
#define SH_DOT_ACTIVE   0x2945   // 翻页激活点
#define SH_DOT_IDLE     0xC618   // 翻页未激活点

// 家具剪影柔化色（无自定义背景图时的默认温馨家居装饰）
#define SH_FURN_WOOD    0xE676   // 浅原木色
#define SH_FURN_SOFA    0xDEBA   // 浅米灰沙发色
#define SH_FURN_SHADE   0xD699   // 柔和投影色

// ------------------------- 配置与背景图持久化 -------------------------
#define CFG_MAGIC 0xF5A50001
#define BG_PATH   "/bg.bin"
#define BG_BYTES  (240 * 240 * 2)

struct Config {
  uint32_t magic;
  char     ssid[32];
  char     pass[64];
  char     host[32];
  uint16_t port;
};
Config cfg;
Preferences prefs;   // NVS，替代 ESP8266 的 EEPROM

String cfgSSID, cfgPass, cfgHost;
uint16_t cfgPort = DEF_PORT;
bool     hasCfg  = false;

bool     fsReady     = false;
bool     hasBgImg    = false;
File     bgFile;
File     uploadFile;
bool     bgUploadOk  = false;

void checkBgFile() {
  if (bgFile) bgFile.close();
  hasBgImg = false;
  if (!fsReady) return;
  if (LittleFS.exists(BG_PATH)) {
    File f = LittleFS.open(BG_PATH, "r");
    if (f && f.size() == BG_BYTES) {
      bgFile = f;
      hasBgImg = true;
      Serial.println("[BG] 已加载自定义 240x240 背景图");
    } else if (f) {
      f.close();
    }
  }
}

void loadConfig() {
  prefs.begin("fnosmon", true);              // 只读打开
  prefs.getBytes("cfg", &cfg, sizeof(cfg));
  prefs.end();
  if (cfg.magic != CFG_MAGIC) {
    memset(&cfg, 0, sizeof(cfg));
    strncpy(cfg.host, DEF_HOST, sizeof(cfg.host) - 1);
    cfg.port = DEF_PORT;
  }
  cfgSSID = String(cfg.ssid);
  cfgPass = String(cfg.pass);
  cfgHost = String(cfg.host);
  cfgPort = cfg.port ? cfg.port : DEF_PORT;
  hasCfg  = cfgSSID.length() > 0 && cfgHost.length() > 0;
}

void saveConfig(const String& ssid, const String& pass, const String& host, uint16_t port) {
  memset(&cfg, 0, sizeof(cfg));
  cfg.magic = CFG_MAGIC;
  strncpy(cfg.ssid, ssid.c_str(), sizeof(cfg.ssid) - 1);
  strncpy(cfg.pass, pass.c_str(), sizeof(cfg.pass) - 1);
  strncpy(cfg.host, host.c_str(), sizeof(cfg.host) - 1);
  cfg.port = port;
  prefs.begin("fnosmon", false);
  prefs.putBytes("cfg", &cfg, sizeof(cfg));
  prefs.end();
}

// ------------------------- 数据结构 -------------------------
struct Disk {
  String mount;
  float  pct     = -1;
  float  usedGb  = -1;
  float  totalGb = -1;
};

struct Stats {
  String hostname;
  float  cpu         = -1;
  float  temp        = -1;
  float  mem         = -1;
  float  memUsedMb   = -1;
  float  memTotalMb  = -1;
  float  disk        = -1;
  float  diskUsedGb  = -1;
  float  diskTotalGb = -1;
  long   uptime      = -1;
  float  rx          = -1;
  float  tx          = -1;
  String kernel;
  float  load1 = -1, load5 = -1, load15 = -1;
  float  swapUsedMb = -1, swapTotalMb = -1;
  Disk   disks[4];
  int    diskCount = 0;
  bool   valid     = false;
};
Stats st;

uint32_t lastFetch       = 0;
uint32_t lastClockCheck  = 0;
int      page            = 0;
bool     asleep          = false;
bool     staticDrawn     = false;
bool     apMode          = false;
uint32_t disconnectSince = 0;

// 局部刷新缓存
String lastClockStr   = "";
String lastDateStr    = "";
String lastHostTag    = "";
String lastTileVal[4] = {"", "", "", ""};
String lastCtrlNet    = "";
String lastCtrlRun    = "";
String lastP2Val[4]   = {"", "", "", ""};

// ------------------------- 工具与绘图辅助 -------------------------
String fmtNet(float kb) {
  if (kb < 0) return "--";
  if (kb >= 1024.0) return String(kb / 1024.0, 1) + "M";
  return String(kb, 0) + "K";
}

String fmtUptimeShort(long sec) {
  if (sec < 0) return "--";
  long d = sec / 86400;
  long h = (sec % 86400) / 3600;
  long m = (sec % 3600) / 60;
  if (d > 0) return String(d) + "天" + String(h) + "时";
  return String(h) + "时" + String(m) + "分";
}

static uint16_t lerpColor565(uint16_t c1, uint16_t c2, uint8_t t) {
  int r1 = (c1 >> 11) & 0x1F, g1 = (c1 >> 5) & 0x3F, b1 = c1 & 0x1F;
  int r2 = (c2 >> 11) & 0x1F, g2 = (c2 >> 5) & 0x3F, b2 = c2 & 0x1F;
  int r = r1 + ((r2 - r1) * t) / 255;
  int g = g1 + ((g2 - g1) * t) / 255;
  int b = b1 + ((b2 - b1) * t) / 255;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

void cn(int x, int yTop, const char* s, uint16_t color) {
  u8f.setFont(CN_FONT);
  u8f.setFontMode(1);
  u8f.setForegroundColor(color);
  u8f.drawUTF8(x, yTop + u8f.getFontAscent(), s);
}

static void cnCentered(int cx, int yTop, const char* s, uint16_t color) {
  u8f.setFont(CN_FONT);
  u8f.setFontMode(1);
  u8f.setForegroundColor(color);
  int w = u8f.getUTF8Width(s);
  u8f.drawUTF8(cx - w / 2, yTop + u8f.getFontAscent(), s);
}

// 绘制默认暖白智能家居客厅氛围背景（无自定义图片时使用）
static void drawDefaultHomeScene(int x, int y, int w, int h) {
  for (int row = 0; row < h; row++) {
    int sy = y + row;
    if (sy < 0 || sy >= 240) continue;
    uint16_t c = (sy < 102)
      ? lerpColor565(SH_WALL_TOP, SH_WALL_BOT, (uint8_t)((sy * 255) / 102))
      : SH_BODY_BG;
    gfx->drawFastHLine(x, sy, w, c);
  }
  if (y < 102 && x + w > 125) {
    // 极简吊灯 (x=175)
    gfx->drawFastVLine(175, 0, 26, SH_FURN_SHADE);
    gfx->fillTriangle(164, 35, 175, 25, 186, 35, COL_WHITE);
    gfx->drawFastHLine(164, 35, 23, SH_FURN_SHADE);

    // 极简原木电视柜与绿植剪影
    gfx->fillRoundRect(136, 82, 88, 17, 3, SH_FURN_WOOD);
    gfx->drawFastVLine(165, 83, 15, SH_FURN_SHADE);
    gfx->drawFastVLine(195, 83, 15, SH_FURN_SHADE);
    gfx->fillRect(144, 99, 3, 3, SH_FURN_SHADE);
    gfx->fillRect(213, 99, 3, 3, SH_FURN_SHADE);
    gfx->fillRoundRect(148, 72, 8, 10, 2, SH_FURN_SOFA);
    gfx->drawLine(152, 72, 148, 61, SH_FURN_SHADE);
    gfx->drawLine(152, 72, 156, 63, SH_FURN_SHADE);
    gfx->fillCircle(148, 61, 2, SH_FURN_WOOD);
    gfx->fillCircle(156, 63, 2, SH_FURN_WOOD);
  }
}

// 统一背景恢复函数：优先从 LittleFS 读取自定义背景图，否则绘制默认家居场景
static void restoreBgRect(int x, int y, int w, int h) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > 240) w = 240 - x;
  if (y + h > 240) h = 240 - y;
  if (w <= 0 || h <= 0) return;

  if (hasBgImg && bgFile) {
    static uint16_t lineBuf[240];
    for (int row = 0; row < h; row++) {
      uint32_t offset = ((uint32_t)(y + row) * 240 + (uint32_t)x) * 2;
      if (bgFile.seek(offset)) {
        size_t n = bgFile.read((uint8_t*)lineBuf, w * 2);
        if (n == (size_t)(w * 2)) {
          gfx->pushImage(x, y + row, w, 1, lineBuf);
          continue;
        }
      }
      drawDefaultHomeScene(x, y + row, w, 1);
    }
  } else {
    drawDefaultHomeScene(x, y, w, h);
  }
}

// 绘制顶部装饰图标：WiFi 信号 + 设置齿轮
static void drawTopIcons() {
  int wx = 196, wy = 23;
  gfx->fillCircle(wx, wy, 2, SH_TEXT_MAIN);
  gfx->drawArc(wx, wy, 6, 5, 135, 225, SH_TEXT_MAIN, SH_WALL_TOP, true);
  gfx->drawArc(wx, wy, 10, 9, 135, 225, SH_TEXT_MAIN, SH_WALL_TOP, true);

  int gx = 220, gy = 18;
  gfx->drawCircle(gx, gy, 5, SH_TEXT_MAIN);
  gfx->drawCircle(gx, gy, 2, SH_TEXT_MAIN);
  for (int a = 0; a < 360; a += 45) {
    float r = a * 0.017453f;
    int px = gx + (int)roundf(7 * cosf(r));
    int py = gy + (int)roundf(7 * sinf(r));
    gfx->fillCircle(px, py, 1, SH_TEXT_MAIN);
  }
}

// 第一屏底部卡片右上角极简图标（14×14 px）
static void drawMainCardIcon(int x, int y, int type) {
  uint16_t col = SH_ICON_LINE;
  if (type == 0) {
    gfx->drawFastVLine(x + 4, y + 2, 10, col);
    gfx->drawLine(x + 1, y + 5, x + 4, y + 2, col);
    gfx->drawLine(x + 7, y + 5, x + 4, y + 2, col);

    gfx->drawFastVLine(x + 10, y + 2, 10, SH_AMBER_DARK);
    gfx->drawLine(x + 7, y + 9, x + 10, y + 12, SH_AMBER_DARK);
    gfx->drawLine(x + 13, y + 9, x + 10, y + 12, SH_AMBER_DARK);
  } else {
    gfx->drawCircle(x + 7, y + 7, 6, col);
    gfx->drawFastVLine(x + 7, y + 4, 4, SH_AMBER_DARK);
    gfx->drawFastHLine(x + 7, y + 7, 3, SH_AMBER_DARK);
  }
}

// 第二屏卡片中部极简线框图标（22×19 px）
static void drawDetailIcon(int x, int y, int idx) {
  uint16_t col = SH_ICON_LINE;
  switch (idx) {
    case 0: // 内存容量
      gfx->drawRoundRect(x, y + 2, 22, 13, 2, col);
      gfx->drawRect(x + 3,  y + 5, 4, 5, col);
      gfx->drawRect(x + 9,  y + 5, 4, 5, SH_AMBER_DARK);
      gfx->drawRect(x + 15, y + 5, 4, 5, col);
      for (int p = 3; p <= 18; p += 3) {
        gfx->drawFastVLine(x + p, y + 15, 3, col);
      }
      break;

    case 1: // 磁盘容量
      gfx->drawRoundRect(x + 1, y + 1, 20, 17, 3, col);
      gfx->drawCircle(x + 11, y + 7, 3, col);
      gfx->drawFastHLine(x + 2, y + 12, 18, col);
      gfx->fillCircle(x + 5, y + 15, 1, SH_AMBER_DARK);
      gfx->drawFastHLine(x + 11, y + 15, 7, col);
      break;

    case 2: // 系统负载
      gfx->drawRoundRect(x, y + 1, 22, 17, 3, col);
      gfx->drawFastHLine(x + 3,  y + 10, 4, col);
      gfx->drawLine(x + 7,  y + 10, x + 9,  y + 5,  SH_AMBER_DARK);
      gfx->drawLine(x + 9,  y + 5,  x + 12, y + 14, SH_AMBER_DARK);
      gfx->drawLine(x + 12, y + 14, x + 15, y + 8,  SH_AMBER_DARK);
      gfx->drawFastHLine(x + 15, y + 10, 4, col);
      break;

    case 3: // 交换空间
      gfx->drawFastHLine(x + 2, y + 5, 17, SH_AMBER_DARK);
      gfx->drawLine(x + 14, y + 2, x + 19, y + 5, SH_AMBER_DARK);
      gfx->drawLine(x + 14, y + 8, x + 19, y + 5, SH_AMBER_DARK);

      gfx->drawFastHLine(x + 3, y + 13, 17, col);
      gfx->drawLine(x + 8, y + 10, x + 3, y + 13, col);
      gfx->drawLine(x + 8, y + 16, x + 3, y + 13, col);
      break;
  }
}

// 绘制底部翻页指示点
static void drawPageDots(int activePage) {
  restoreBgRect(108, 229, 24, 10);
  gfx->fillCircle(114, 234, 3, activePage == 0 ? SH_DOT_ACTIVE : SH_DOT_IDLE);
  gfx->fillCircle(126, 234, 3, activePage == 1 ? SH_DOT_ACTIVE : SH_DOT_IDLE);
}

// ------------------------- 按键扫描（消抖 12ms，支持 K2 / K4 长按进配网）-------------------------
struct KeyState {
  int      pin;
  bool     stableHigh;
  bool     wasHigh;
  bool     rawHigh;
  uint32_t changeMs;
  uint32_t downSince;
  bool     longFired;
};
static KeyState ks[3] = {
  {K1_PIN, true, true, true, 0, 0, false},
  {K2_PIN, true, true, true, 0, 0, false},
  {K4_PIN, true, true, true, 0, 0, false}
};
static const int KEY_NO[3] = {1, 2, 4};
#define NPAGES 2

// 返回值：0=无动作；1/2/4=对应按键短按；-2=K2 长按；-4=K4 长按
int scanKeys() {
  int action = 0;
  for (int i = 0; i < 3; i++) {
    bool raw = digitalRead(ks[i].pin) == HIGH;
    if (raw != ks[i].rawHigh) { ks[i].rawHigh = raw; ks[i].changeMs = millis(); }
    if (millis() - ks[i].changeMs >= 12) ks[i].stableHigh = ks[i].rawHigh;

    if (ks[i].stableHigh != ks[i].wasHigh) {
      if (ks[i].stableHigh == false) {
        ks[i].downSince = millis();
        ks[i].longFired = false;
      } else {
        if (!ks[i].longFired && millis() - ks[i].downSince >= 10) action = KEY_NO[i];
        ks[i].downSince = 0;
        ks[i].longFired = false;
      }
      ks[i].wasHigh = ks[i].stableHigh;
    }
    // K2 (i==1) 或 K4 (i==2) 长按达到 1.5s 触发进配网
    if (!ks[i].stableHigh && (i == 1 || i == 2) && !ks[i].longFired &&
        millis() - ks[i].downSince >= KEY_LONG_MS) {
      ks[i].longFired = true;
      action = -KEY_NO[i];
    }
  }
  return action;
}

// ------------------------- Web 配置、背景图上传与无损截屏 -------------------------
String htmlPage(const String& body) {
  return "<!doctype html><html lang='zh'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1'>"
    "<title>NAS 监控设置</title><style>"
    "*{box-sizing:border-box;margin:0;padding:0}"
    "body{font-family:-apple-system,'PingFang SC',sans-serif;"
    "background:#F5F2ED;color:#2A2A2A;min-height:100vh;padding:22px 16px}"
    ".head{display:flex;align-items:center;gap:10px;margin:4px 0 14px}"
    ".dot{width:10px;height:10px;border-radius:50%;background:#F4BC62}"
    "h1{font-size:20px;font-weight:700}"
    ".card{background:#FCFBF9;border:1px solid #E4DFD8;border-radius:16px;padding:18px;margin-bottom:16px}"
    "h2{font-size:15px;font-weight:600;margin-bottom:12px;color:#2A2A2A}"
    "label{display:block;font-size:12px;color:#6E6A66;margin:12px 0 5px}"
    "label:first-of-type{margin-top:0}"
    "input,select{width:100%;padding:11px 12px;font-size:15px;border-radius:10px;border:1px solid #DCD6CD;"
    "background:#F7F5F0;color:#2A2A2A;outline:none}"
    "select{margin-bottom:6px}"
    "button{margin-top:16px;width:100%;padding:13px;font-size:15px;font-weight:600;border:0;"
    "border-radius:12px;background:#F4BC62;color:#2A2A2A;cursor:pointer}"
    ".btn-sub{background:#ECE7E0;color:#6E6A66;margin-top:10px}"
    ".preview-wrap{display:flex;align-items:center;gap:14px;margin-top:12px}"
    "canvas{width:96px;height:96px;border-radius:12px;border:1px solid #DCD6CD;background:#EFECE6}"
    ".tip{color:#8C867E;font-size:12px;line-height:1.5}"
    ".ok{font-size:17px;text-align:center;margin:20px 0}.ok b{color:#D98A1C}"
    "</style></head><body>" + body + "</body></html>";
}

String htmlForm() {
  String body = "<div class='head'><span class='dot'></span><h1>NAS 智能监控屏设置</h1></div>"
    "<div class='card'><h2>1. 屏幕截图与自定义背景（240×240）</h2>"
    "<button type='button' class='btn-sub' style='margin-top:0;margin-bottom:14px;color:#2A2A2A' onclick=\"window.open('/shot','_blank')\">截取当前屏幕无损原图 (/shot)</button>"
    "<input type='file' id='bgf' accept='image/*'>"
    "<div class='preview-wrap'><canvas id='cv' width='240' height='240'></canvas>"
    "<div class='tip'>选择图片后自动居中裁剪为 240×240。<br>建议选<b>浅色简约图</b>，顶部时钟会更清晰。</div></div>"
    "<button type='button' onclick='uploadBg()'>上传并应用背景图</button>"
    "<button type='button' class='btn-sub' onclick='clearBg()'>恢复默认家居背景</button>"
    "<div id='bgmsg' class='tip' style='margin-top:8px;text-align:center'></div></div>"

    "<form class='card' method='POST' action='/save'><h2>2. 网络与飞牛 NAS 配置</h2>"
    "<label>WiFi 名称（2.4G）</label>"
    "<select id='sel'><option value=''>— 扫描周围 WiFi / 手动输入 —</option></select>"
    "<input id='ssid' name='ssid' value='" + cfgSSID + "' placeholder='选择或输入 WiFi 名称'>"
    "<label>WiFi 密码</label><input name='pass' type='password' value='" + cfgPass + "' placeholder='WiFi 密码'>"
    "<label>NAS 局域网 IP</label><input name='host' value='" + cfgHost + "' placeholder='例 192.168.1.50'>"
    "<label>NAS 端口</label><input name='port' inputmode='numeric' value='" + String(cfgPort) + "'>"
    "<button type='submit'>保存配置并重启</button></form>"

    "<script>"
    "fetch('/scan').then(r=>r.json()).then(l=>{"
    "var s=document.getElementById('sel');"
    "l.forEach(x=>{var o=document.createElement('option');o.value=x;o.textContent=x;s.appendChild(o);});"
    "}).catch(()=>{});"
    "document.getElementById('sel').onchange=function(){if(this.value)document.getElementById('ssid').value=this.value;};"
    "var hasImg=false,cv=document.getElementById('cv'),ctx=cv.getContext('2d');"
    "ctx.fillStyle='#F5F2ED';ctx.fillRect(0,0,240,240);"
    "document.getElementById('bgf').onchange=function(e){"
    "var f=e.target.files[0];if(!f)return;"
    "var img=new Image();img.onload=function(){"
    "var s=Math.max(240/img.width,240/img.height),w=img.width*s,h=img.height*s;"
    "ctx.clearRect(0,0,240,240);ctx.drawImage(img,(240-w)/2,(240-h)/2,w,h);hasImg=true;"
    "};img.src=URL.createObjectURL(f);};"
    "function uploadBg(){"
    "var m=document.getElementById('bgmsg');"
    "if(!hasImg){m.textContent='请先选择一张图片';return;}"
    "m.textContent='正在转换并上传...';"
    "var d=ctx.getImageData(0,0,240,240).data,buf=new ArrayBuffer(240*240*2),v=new DataView(buf);"
    "for(var i=0,p=0;i<d.length;i+=4,p+=2){"
    "var c=((d[i]&0xF8)<<8)|((d[i+1]&0xFC)<<3)|(d[i+2]>>3);v.setUint16(p,c,true);}"
    "var fd=new FormData();fd.append('bg',new Blob([buf],{type:'application/octet-stream'}),'bg.bin');"
    "fetch('/upload_bg',{method:'POST',body:fd}).then(r=>r.text()).then(t=>{"
    "m.textContent=t=='OK'?'上传成功，屏幕已更新！':'上传失败：请检查 Arduino Flash Size 是否分配了 FS';});}"
    "function clearBg(){fetch('/clear_bg').then(()=>{document.getElementById('bgmsg').textContent='已恢复默认背景';});}"
    "</script>";
  return htmlPage(body);
}

void handleRoot() { server.send(200, "text/html; charset=utf-8", htmlForm()); }

void handleScan() {
  int n = WiFi.scanNetworks();
  String list[15];
  int cnt = 0;
  if (n > 0) {
    for (int i = 0; i < n && cnt < 15; i++) {
      String s = WiFi.SSID(i);
      if (s.length() == 0) continue;
      bool dup = false;
      for (int j = 0; j < cnt; j++) if (list[j] == s) { dup = true; break; }
      if (!dup) list[cnt++] = s;
    }
  }
  WiFi.scanDelete();

  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < cnt; i++) arr.add(list[i]);
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleBgUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    bgUploadOk = false;
    if (!fsReady) return;
    if (bgFile) bgFile.close();
    uploadFile = LittleFS.open(BG_PATH, "w");
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) uploadFile.write(upload.buf, upload.currentSize);
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) {
      size_t sz = uploadFile.size();
      uploadFile.close();
      bgUploadOk = (sz == BG_BYTES);
    }
    checkBgFile();
    if (!apMode && !asleep) staticDrawn = false;
  }
}

void handleClearBg() {
  if (bgFile) bgFile.close();
  hasBgImg = false;
  if (fsReady && LittleFS.exists(BG_PATH)) LittleFS.remove(BG_PATH);
  if (!apMode && !asleep) staticDrawn = false;
  server.send(200, "text/plain", "OK");
}

void handleSave() {
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  String host = server.arg("host");
  uint16_t port = server.arg("port").toInt();
  if (port == 0) port = DEF_PORT;
  ssid.trim(); host.trim();
  if (ssid.length() == 0 || host.length() == 0) {
    String eb = "<div class='card'><div class='ok'>WiFi 名称和 NAS IP 不能为空</div>"
                "<div class='tip'><a href='/' style='color:#D98A1C'>返回修改</a></div></div>";
    server.send(200, "text/html; charset=utf-8", htmlPage(eb));
    return;
  }
  saveConfig(ssid, pass, host, port);
  String sb = "<div class='card'><div class='ok'>已保存，<b>正在重启</b></div>"
              "<div class='tip'>请退出热点，回到路由器 WiFi</div></div>";
  server.send(200, "text/html; charset=utf-8", htmlPage(sb));
  delay(1500);
  ESP.restart();
}

// 前置声明
void drawMainStatic();
void updateMain();
void drawDetailStatic();
void updateDetail();

// 网页无损截屏接口：分 8 条离屏渲染当前页面并输出 240x240 24位 BMP 原图
void handleScreenshot() {
  const int STRIP_H = 30;  // 240*30*2 = 14.4KB，确保低内存稳定运行
  TFT_eSprite spr = TFT_eSprite(&tft);
  spr.setColorDepth(16);
  if (!spr.createSprite(240, STRIP_H)) {
    server.send(500, "text/plain", "Out of Memory");
    return;
  }

  WiFiClient client = server.client();
  client.setNoDelay(true);

  uint32_t imgSize  = 240UL * 240UL * 3UL;
  uint32_t fileSize = 54UL + imgSize;
  uint8_t header[54] = {
    'B', 'M',
    (uint8_t)fileSize, (uint8_t)(fileSize >> 8), (uint8_t)(fileSize >> 16), (uint8_t)(fileSize >> 24),
    0, 0, 0, 0,
    54, 0, 0, 0,
    40, 0, 0, 0,
    240, 0, 0, 0,
    0x10, 0xFF, 0xFF, 0xFF,  // -240（从上到下扫描）
    1, 0,
    24, 0
  };

  client.print("HTTP/1.1 200 OK\r\n"
               "Content-Type: image/bmp\r\n"
               "Content-Disposition: inline; filename=\"esp32s3_shot.bmp\"\r\n"
               "Content-Length: " + String(fileSize) + "\r\n"
               "Connection: close\r\n\r\n");
  client.write(header, 54);

  // 切换绘图目标到离屏 Sprite
  gfx = &spr;
  u8f.begin(spr);
  uint8_t rowBuf[240 * 3];

  for (int stripY = 0; stripY < 240; stripY += STRIP_H) {
    spr.resetViewport();
    spr.fillSprite(SH_BODY_BG);
    spr.setViewport(0, -stripY, 240, 240);

    if (page == 0) {
      drawMainStatic();
      updateMain();
    } else {
      drawDetailStatic();
      updateDetail();
    }

    // 读取像素前重置视口，避免叠加负偏移导致越界全白
    spr.resetViewport();

    for (int y = 0; y < STRIP_H; y++) {
      for (int x = 0; x < 240; x++) {
        uint16_t c = spr.readPixel(x, y);
        rowBuf[x * 3 + 0] = (uint8_t)((c & 0x1F) * 255 / 31);         // B
        rowBuf[x * 3 + 1] = (uint8_t)(((c >> 5) & 0x3F) * 255 / 63);  // G
        rowBuf[x * 3 + 2] = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31); // R
      }
      client.write(rowBuf, sizeof(rowBuf));
    }
    yield();
  }

  // 释放离屏画布并恢复真实屏幕指针
  spr.deleteSprite();
  gfx = &tft;
  u8f.begin(tft);
}

void setupWebRoutes() {
  server.on("/", handleRoot);
  server.on("/scan", handleScan);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/upload_bg", HTTP_POST, []() {
    server.send(200, "text/plain", bgUploadOk ? "OK" : "FAIL");
  }, handleBgUpload);
  server.on("/clear_bg", handleClearBg);
  server.on("/shot", handleScreenshot);
  server.onNotFound(handleRoot);
  server.begin();
}

void drawStep(int y, const char* num, const char* text) {
  tft.fillRoundRect(8, y, 224, 34, 10, COL_BARBG);
  tft.fillRoundRect(18, y + 7, 20, 20, 6, COL_CYAN);
  tft.setTextDatum(TL_DATUM);
  tft.setTextPadding(0);
  tft.setTextFont(2);
  tft.setTextColor(COL_BG, COL_CYAN);
  tft.setCursor(23, y + 10);
  tft.print(num);
  cn(50, y + 9, text, COL_WHITE);
}

void startAP(const char* reason) {
  apMode = true;
  asleep = false;
  Serial.println("[AP] 进入配网，原因: " + String(reason));
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID);
  delay(300);
  dnsServer.start(53, "*", apIP);
  setupWebRoutes();

  tft.fillScreen(COL_BG);
  tft.fillCircle(14, 12, 4, COL_CYAN);
  cn(28, 5, "配网与背景设置", COL_WHITE);
  tft.drawLine(0, 24, 240, 24, COL_GREY);

  drawStep(34,  "1", "连接热点 FNOS-Monitor");
  drawStep(74,  "2", "浏览器打开 192.168.4.1");
  drawStep(114, "3", "配置网络或上传背景图");

  tft.fillRoundRect(8, 156, 224, 66, 12, COL_BARBG);
  cn(20, 164, "热点", COL_GREY);
  tft.setTextDatum(TL_DATUM);
  tft.setTextPadding(0);
  tft.setTextFont(2);
  tft.setTextColor(COL_CYAN);
  tft.setCursor(20, 186); tft.print(AP_SSID);
  cn(130, 164, "网址", COL_GREY);
  tft.setTextColor(COL_CYAN);
  tft.setCursor(130, 186); tft.print("192.168.4.1");
}

// ------------------------- 网络与数据 -------------------------
void drawConnectingStatic() {
  tft.fillScreen(COL_BG);
  tft.fillCircle(14, 12, 4, COL_CYAN);
  cn(28, 5, "正在连接", COL_WHITE);
  tft.drawLine(0, 24, 240, 24, COL_GREY);

  tft.fillRoundRect(8, 56, 224, 104, 14, COL_BARBG);
  cn(24, 78, "正在连接 WiFi", COL_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.setTextPadding(0);
  tft.setTextFont(2);
  tft.setTextColor(COL_GREY);
  tft.setCursor(24, 110);
  tft.print(cfgSSID);
}

void drawConnectingAnim(uint8_t step) {
  for (uint8_t i = 0; i < 3; i++) {
    uint16_t c = (i == step % 3) ? COL_CYAN : COL_BARBG;
    tft.fillCircle(26 + i * 18, 140, 5, c);
  }
}

bool connectSTA(uint32_t timeoutMs) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfgSSID.c_str(), cfgPass.c_str());
  uint32_t t0 = millis();
  uint8_t step = 0;
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
    delay(300);
    step++;
    drawConnectingAnim(step);
  }
  return WiFi.status() == WL_CONNECTED && WiFi.localIP().toString() != "0.0.0.0";
}

bool fetchStats() {
  if (WiFi.status() != WL_CONNECTED) return false;

  String url = "http://" + cfgHost + ":" + String(cfgPort) + "/status";
  HTTPClient http;
  WiFiClient client;
  http.setTimeout(5000);
  if (!http.begin(client, url)) return false;

  int code = http.GET();
  if (code != 200) { http.end(); return false; }
  String payload = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) return false;

  st.hostname    = doc["hostname"] | "NAS";
  st.cpu         = doc["cpu_usage"].is<float>()     ? doc["cpu_usage"].as<float>()     : -1;
  st.temp        = doc["cpu_temp"].is<float>()      ? doc["cpu_temp"].as<float>()      : -1;
  st.mem         = doc["mem_usage"].is<float>()     ? doc["mem_usage"].as<float>()     : -1;
  st.memUsedMb   = doc["mem_used_mb"].is<float>()   ? doc["mem_used_mb"].as<float>()   : -1;
  st.memTotalMb  = doc["mem_total_mb"].is<float>()  ? doc["mem_total_mb"].as<float>()  : -1;
  st.disk        = doc["disk_used_pct"].is<float>() ? doc["disk_used_pct"].as<float>() : -1;
  st.diskUsedGb  = doc["disk_used_gb"].is<float>()  ? doc["disk_used_gb"].as<float>()  : -1;
  st.diskTotalGb = doc["disk_total_gb"].is<float>() ? doc["disk_total_gb"].as<float>() : -1;
  st.uptime      = doc["uptime_sec"].is<long>()     ? doc["uptime_sec"].as<long>()     : -1;
  st.rx          = doc["net_rx_kb"].is<float>()     ? doc["net_rx_kb"].as<float>()     : -1;
  st.tx          = doc["net_tx_kb"].is<float>()     ? doc["net_tx_kb"].as<float>()     : -1;
  st.kernel      = doc["kernel"].is<const char*>()  ? doc["kernel"].as<const char*>()  : "";
  st.load1       = doc["load1"].is<float>()         ? doc["load1"].as<float>()         : -1;
  st.load5       = doc["load5"].is<float>()         ? doc["load5"].as<float>()         : -1;
  st.load15      = doc["load15"].is<float>()        ? doc["load15"].as<float>()        : -1;
  st.swapUsedMb  = doc["swap_used_mb"].is<float>()  ? doc["swap_used_mb"].as<float>()  : -1;
  st.swapTotalMb = doc["swap_total_mb"].is<float>() ? doc["swap_total_mb"].as<float>() : -1;
  st.valid       = true;
  return true;
}

// ------------------------- 页面 0：暖白智能家居面板主屏 -------------------------
#define TILE_W  52
#define TILE_H  49
#define TILE_Y  103
#define TILE_X0 8
#define TILE_G  5

void drawMainStatic() {
  lastClockStr = "";
  lastDateStr  = "";
  lastHostTag  = "";
  for (int i = 0; i < 4; i++) lastTileVal[i] = "";
  lastCtrlNet = "";
  lastCtrlRun = "";

  // 1. 铺设整屏背景
  restoreBgRect(0, 0, 240, 240);
  drawTopIcons();

  // 2. 中部 4 格场景式指标卡（CPU 橙色高亮，文字全部纯白）
  const char* tileLabels[4] = {"CPU", "内存", "磁盘", "温度"};
  for (int i = 0; i < 4; i++) {
    int x = TILE_X0 + i * (TILE_W + TILE_G);
    uint16_t bg = (i == 0) ? SH_AMBER : SH_CARD;
    uint16_t lb = (i == 0) ? COL_WHITE : SH_TEXT_SUB;
    gfx->fillRoundRect(x, TILE_Y, TILE_W, TILE_H, 10, bg);
    if (i != 0) gfx->drawRoundRect(x, TILE_Y, TILE_W, TILE_H, 10, SH_CARD_BDR);
    cnCentered(x + TILE_W / 2, TILE_Y + 29, tileLabels[i], lb);
  }

  // 3. 分组标题：“系统控制”
  cn(10, 158, "系统控制", SH_TEXT_MAIN);

  // 4. 底部 2 张控制卡片
  gfx->fillRoundRect(8, 178, 109, 48, 11, SH_CARD);
  gfx->drawRoundRect(8, 178, 109, 48, 11, SH_CARD_BDR);
  cn(18, 184, "网络速率", SH_TEXT_MAIN);
  drawMainCardIcon(95, 185, 0);

  gfx->fillRoundRect(123, 178, 109, 48, 11, SH_CARD);
  gfx->drawRoundRect(123, 178, 109, 48, 11, SH_CARD_BDR);
  cn(133, 184, "运行状态", SH_TEXT_MAIN);
  drawMainCardIcon(210, 185, 1);

  // 5. 底部翻页圆点
  drawPageDots(0);
}

void updateClockArea() {
  time_t now = time(nullptr);
  String clk = "--:--";
  String dt  = st.hostname.length() ? st.hostname : "FNOS NAS";

  if (now > 1600000000) {
    struct tm* t = localtime(&now);
    char cbuf[8];
    snprintf(cbuf, sizeof(cbuf), "%02d:%02d", t->tm_hour, t->tm_min);
    clk = String(cbuf);

    const char* wdays[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char dbuf[28];
    snprintf(dbuf, sizeof(dbuf), "%d月%d日 %s", t->tm_mon + 1, t->tm_mday, wdays[t->tm_wday]);
    dt = String(dbuf);
  }

  if (clk != lastClockStr) {
    lastClockStr = clk;
    restoreBgRect(12, 12, 128, 40);
    u8f.setFont(FONT_CLOCK);
    u8f.setFontMode(1);
    u8f.setForegroundColor(SH_TEXT_MAIN);
    u8f.drawUTF8(14, 48, clk.c_str());
  }

  if (dt != lastDateStr) {
    lastDateStr = dt;
    restoreBgRect(12, 54, 132, 22);
    cn(14, 56, dt.c_str(), SH_TEXT_SUB);
  }
}

void updateMain() {
  updateClockArea();

  String hostTag = st.hostname.length() ? st.hostname : "FNOS";
  if (hostTag != lastHostTag) {
    lastHostTag = hostTag;
    restoreBgRect(110, 157, 122, 19);
    u8f.setFont(FONT_BOLD_12);
    u8f.setFontMode(1);
    u8f.setForegroundColor(SH_TEXT_MUTED);
    int hw = u8f.getUTF8Width(hostTag.c_str());
    u8f.drawUTF8(230 - hw, 171, hostTag.c_str());
  }

  String vals[4];
  vals[0] = (st.cpu  < 0) ? "--" : String(st.cpu,  0) + "%";
  vals[1] = (st.mem  < 0) ? "--" : String(st.mem,  0) + "%";
  vals[2] = (st.disk < 0) ? "--" : String(st.disk, 0) + "%";
  vals[3] = (st.temp < 0) ? "--" : String(st.temp, 0) + "C";

  for (int i = 0; i < 4; i++) {
    if (vals[i] != lastTileVal[i]) {
      lastTileVal[i] = vals[i];
      int x = TILE_X0 + i * (TILE_W + TILE_G);
      uint16_t bg = (i == 0) ? SH_AMBER : SH_CARD;
      uint16_t fg = (i == 0) ? COL_WHITE : SH_TEXT_MAIN;
      gfx->fillRect(x + 3, TILE_Y + 5, TILE_W - 6, 21, bg);
      u8f.setFont(FONT_BOLD_14);
      u8f.setFontMode(1);
      u8f.setForegroundColor(fg);
      int vw = u8f.getUTF8Width(vals[i].c_str());
      u8f.drawUTF8(x + (TILE_W - vw) / 2, TILE_Y + 23, vals[i].c_str());
    }
  }

  String txStr = fmtNet(st.tx);
  String rxStr = fmtNet(st.rx);
  String netKey = txStr + "|" + rxStr;
  if (netKey != lastCtrlNet) {
    lastCtrlNet = netKey;
    gfx->fillRect(14, 203, 98, 19, SH_CARD);

    u8f.setFont(FONT_BOLD_12);
    u8f.setFontMode(1);
    u8f.setForegroundColor(SH_TEXT_SUB);

    int x = 18;
    int base = 218;
    gfx->fillTriangle(x, base - 1, x + 3, base - 8, x + 6, base - 1, SH_AMBER_DARK);
    x += 9;
    u8f.drawUTF8(x, base, txStr.c_str());
    x += u8f.getUTF8Width(txStr.c_str()) + 7;

    gfx->fillTriangle(x, base - 8, x + 6, base - 8, x + 3, base - 1, SH_ICON_LINE);
    x += 9;
    u8f.drawUTF8(x, base, rxStr.c_str());
  }

  String runStr = fmtUptimeShort(st.uptime);
  if (runStr != lastCtrlRun) {
    lastCtrlRun = runStr;
    gfx->fillRect(129, 202, 98, 20, SH_CARD);
    cn(133, 204, runStr.c_str(), SH_TEXT_SUB);
  }
}

// ------------------------- 页面 1：暖白智能家居详情页 -------------------------
void drawDetailStatic() {
  for (int i = 0; i < 4; i++) lastP2Val[i] = "";

  restoreBgRect(0, 0, 240, 240);
  cn(12, 11, "设备详情", SH_TEXT_MAIN);

  String ipStr = WiFi.localIP().toString();
  u8f.setFont(FONT_BOLD_12);
  u8f.setFontMode(1);
  u8f.setForegroundColor(SH_TEXT_MUTED);
  int iw = u8f.getUTF8Width(ipStr.c_str());
  u8f.drawUTF8(230 - iw, 24, ipStr.c_str());

  const char* titles[4] = {"内存容量", "磁盘容量", "系统负载", "交换空间"};
  for (int i = 0; i < 4; i++) {
    int c = i % 2, r = i / 2;
    int x = 8 + c * 115;
    int y = 36 + r * 94;
    gfx->fillRoundRect(x, y, 109, 86, 12, SH_CARD);
    gfx->drawRoundRect(x, y, 109, 86, 12, SH_CARD_BDR);

    cn(x + 11, y + 8, titles[i], SH_TEXT_MAIN);
    drawDetailIcon(x + 12, y + 30, i);
  }
  drawPageDots(1);
}

void updateDetail() {
  String vals[4];
  vals[0] = (st.memUsedMb < 0) ? "--" : (String(st.memUsedMb / 1024.0, 1) + "/" + String(st.memTotalMb / 1024.0, 0) + "G");
  vals[1] = (st.diskUsedGb < 0) ? "--" : (String(st.diskUsedGb, 1) + "/" + String(st.diskTotalGb, 0) + "G");
  vals[2] = (st.load1 < 0) ? "--" : (String(st.load1, 1) + "/" + String(st.load5, 1));
  vals[3] = (st.swapTotalMb > 0) ? (String(st.swapUsedMb / 1024.0, 1) + "/" + String(st.swapTotalMb / 1024.0, 0) + "G") : "未启用";

  for (int i = 0; i < 4; i++) {
    if (vals[i] != lastP2Val[i]) {
      lastP2Val[i] = vals[i];
      int c = i % 2, r = i / 2;
      int x = 8 + c * 115;
      int y = 36 + r * 94;
      gfx->fillRect(x + 8, y + 54, 94, 24, SH_CARD);
      if (i == 3 && st.swapTotalMb <= 0) {
        cn(x + 11, y + 58, "未启用", SH_TEXT_MUTED);
      } else {
        u8f.setFont(FONT_BOLD_14);
        u8f.setFontMode(1);
        u8f.setForegroundColor(SH_TEXT_SUB);
        u8f.drawUTF8(x + 11, y + 73, vals[i].c_str());
      }
    }
  }
}

// ------------------------- 启动 / 主循环 -------------------------
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.printf("[BOOT] heap=%u psram=%u reset=%d\n", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getPsramSize(), (int)esp_reset_reason());

  pinMode(K1_PIN, INPUT_PULLUP);
  pinMode(K2_PIN, INPUT_PULLUP);
  pinMode(K4_PIN, INPUT_PULLUP);

  fsReady = LittleFS.begin(true);   // true = 挂载失败时自动格式化
  Serial.printf("[FS] LittleFS ready=%d\n", fsReady ? 1 : 0);
  checkBgFile();

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(COL_BG);

  u8f.begin(tft);
  u8f.setFont(CN_FONT);
  u8f.setFontMode(1);

  loadConfig();
  if (!hasCfg) {
    startAP("启动无配置");
    return;
  }

  drawConnectingStatic();
  if (connectSTA(15000)) {
    apMode = false;
    disconnectSince = 0;
    setupWebRoutes();
    configTime(8 * 3600, 0, "ntp.aliyun.com", "ntp1.aliyun.com", "pool.ntp.org");
    Serial.println("[WEB] 管理、背景图与截屏地址: http://" + WiFi.localIP().toString());
  } else {
    startAP("STA 连接失败");
  }
  lastFetch = 0;
}

void loop() {
  if (apMode) {
    dnsServer.processNextRequest();
    server.handleClient();
    delay(50);
    return;
  }

  server.handleClient();

  static bool needRedraw = true;

  int act = scanKeys();
  // K2 或 K4 长按 1.5s 均进入 AP 配网界面
  if (act == -2 || act == -4) {
    startAP(act == -4 ? "K4 长按确认" : "K2 长按确认");
    return;
  }
  if (act == 1) {
    page = (page + NPAGES - 1) % NPAGES;
    staticDrawn = false;
    needRedraw = true;
  } else if (act == 2) {
    page = (page + 1) % NPAGES;
    staticDrawn = false;
    needRedraw = true;
  } else if (act == 4) {
    asleep = !asleep;
    if (asleep) {
      tft.fillScreen(COL_BG);
      cnCentered(120, 112, "休眠中", COL_GREY);
    } else {
      staticDrawn = false;
      needRedraw = true;
      lastFetch = 0;
    }
  }

  if (asleep) { delay(50); return; }

  if (WiFi.status() != WL_CONNECTED) {
    if (disconnectSince == 0) {
      disconnectSince = millis();
      staticDrawn = false;
    }
    tft.fillScreen(COL_BG);
    cn(10, 100, "正在重连", COL_RED);
    tft.setTextDatum(TL_DATUM);
    tft.setTextPadding(0);
    tft.setTextFont(2);
    tft.setTextColor(COL_GREY);
    tft.setCursor(10, 126);
    tft.print("status " + String(WiFi.status()));
    tft.setCursor(10, 146);
    tft.print(String((millis() - disconnectSince) / 1000) + "s");
    WiFi.reconnect();
    if (millis() - disconnectSince > 60000) {
      disconnectSince = 0;
      startAP("掉线超时");
    }
    delay(1000);
    return;
  }
  if (disconnectSince != 0) {
    disconnectSince = 0;
    staticDrawn = false;
    needRedraw = true;
  }

  if (millis() - lastFetch >= REFRESH_MS || !st.valid) {
    lastFetch = millis();
    fetchStats();
    needRedraw = true;
  }

  if (page == 0 && staticDrawn && millis() - lastClockCheck >= 1000) {
    lastClockCheck = millis();
    updateClockArea();
  }

  if (needRedraw) {
    needRedraw = false;
    if (page == 0) {
      if (!staticDrawn) { drawMainStatic(); staticDrawn = true; }
      updateMain();
    } else {
      if (!staticDrawn) { drawDetailStatic(); staticDrawn = true; }
      updateDetail();
    }
  }
  delay(10);
}
