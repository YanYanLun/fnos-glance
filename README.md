# fnos-glance · ESP8266 + 240×240 屏监控飞牛 fnOS

ESP8266 通过 WiFi 连接局域网内的飞牛 NAS，实时显示 **CPU 占用/温度、内存、磁盘、上下行网速、运行时长**。

## 运行效果

| 主界面 | 详情页 |
|---|---|
| <img src="assets/screenshot-main.png" width="240" alt="主界面"> | <img src="assets/screenshot-detail.png" width="240" alt="详情页"> |

实拍自 240×240 ST7789 屏。首页放 CPU / 内存 / 磁盘 / 温度 / 上下行网速 / 运行时长，按 K1 翻到第二页看内存与磁盘容量、系统负载、Swap。

## 工作原理

```
┌──────────────┐  HTTP(JSON)   ┌──────────────┐
│  ESP8266 大屏 │ ◀─────────── │  飞牛 fnOS    │
│  240×240 SPI  │   局域网:5234  │  Python 采集服务│
└──────────────┘               └──────────────┘
```

- **NAS 端**：`fnos_status.py` 读本机 `/proc`、`/sys`、磁盘信息，整理成 JSON 用 HTTP 暴露（不依赖 fnOS 私有后台接口）。
- **屏幕端**：ESP8266 定时 `GET /status`，解析后刷到 TFT 屏；断线自动重连，拉不到数据显示「暂无数据」。界面为中文（U8g2 文泉驿字库）。

## NAS 端两种形态（二选一，不要同时起两个 5234 服务）

- **FPK 应用包（推荐，像飞牛应用一样装）**：`fpk/` 目录，打包成 `.fpk` 装进应用中心，桌面出图标、系统托管启停自启，自带状态网页。打包安装见 [`FPK打包说明.md`](FPK打包说明.md)。
- **systemd 脚本（轻量备选）**：`nas_collector/` 目录，SSH 上传脚本 + 开机自启，见 [`nas_collector/NAS安装说明.md`](nas_collector/NAS安装说明.md)。

两种形态对外接口完全一致：`http://飞牛IP:5234/status`（JSON），ESP8266 固件不用改。

## 目录结构

```
PCNet/
├── README.md                         ← 本文件（接线 + 烧录总流程）
├── FPK打包说明.md                     ← FPK 应用打包/安装/排错
├── fpk/                              ← FPK 应用包骨架（推荐）
│   ├── manifest / ICON*.PNG / config / cmd
│   └── app/fnosmon.py                ← 采集服务（网页 + /status JSON）
├── nas_collector/                    ← systemd 备选方案
│   ├── fnos_status.py
│   ├── fnos-collector.service
│   └── NAS安装说明.md
└── esp8266_fnos_monitor/
    └── esp8266_fnos_monitor.ino      ← ESP8266 固件
```

---

## 一、接线（屏幕 ↔ NodeMCU ESP8266）

屏幕排针顺序：`GND VCC SCL SDA RES DC BLK K4 K3 K2 K1`。按键一端在屏内已共地，另一端按下接地，ESP 端用内部上拉。

| 屏幕引脚 | NodeMCU 丝印 | GPIO | 说明 |
|---|---|---|---|
| GND | G | GND | 地 |
| VCC | 3V | 3.3V | **必须 3.3V，不要接 VIN/5V** |
| SCL | D5 | GPIO14 | SPI 时钟 SCK |
| SDA | D7 | GPIO13 | SPI 数据 MOSI |
| RES | D4 | GPIO2 | 复位 |
| DC  | D3 | GPIO0 | 数据/命令 |
| BLK | 3V（常亮） | — | 背光常亮；K4 为软件息屏，不控背光脚 |
| K1 | D1 | GPIO5 | 翻页（主监控 / 详情） |
| K2 | D2 | GPIO4 | 短按=立即刷新；**长按 1.5 秒=进入 AP 配网** |
| K4 | D0 | GPIO16 | 息屏 / 唤醒 |
| 屏上 K3 排针 | **不接** | GPIO12 | GPIO12 是 HSPI MISO，被屏幕硬件 SPI 接管，悬空即可 |

> **不能再接按键的脚**：D3(0/DC)、D4(2/RES)、D5(14/SCL)、D7(13/SDA)，以及 **D6(12/MISO)、D8(15/CS)**——后两个属于 HSPI 总线，接上会被 SPI 接管、上拉失效而浮空误触。可用安全脚只有 **D1(5)、D2(4)、D0(16)** 三个。
> 改线后：同步改固件顶部 `K1_PIN/K2_PIN/K4_PIN` 引脚编号；屏幕 SPI 引脚在 TFT_eSPI 的 `User_Setup.h` 里。

## 二、NAS 端（先做这步，屏幕才有数据）

按 [`nas_collector/NAS安装说明.md`](nas_collector/NAS安装说明.md) 操作：开 SSH → 上传 `fnos_status.py` → 跑通 `http://飞牛IP:5234/status` 能看到 JSON → 注册 systemd 开机自启。

**先在同局域网电脑浏览器访问 `http://飞牛IP:5234/status`，确认能出 JSON，再去弄屏幕。**

## 三、ESP8266 开发环境

1. 安装 Arduino IDE。
2. **加 ESP8266 板包**：文件 → 首选项 → 附加开发板管理器网址，填：
   ```
   https://arduino.esp8266.com/stable/package_esp8266com_index.json
   ```
   工具 → 开发板 → 开发板管理器，搜索 `esp8266` 安装。
3. **装库**（库管理器搜索安装；搜不到 Bodmer 库时，去 GitHub 下 ZIP，IDE 里「项目 → 包含库 → 添加 .ZIP 库」手动装）：
   - `TFT_eSPI`（Bodmer）
   - `U8g2_for_TFT_eSPI`（Bodmer，**中文显示依赖**，已随包内嵌文泉驿字库）
   - `ArduinoJson`（7.x）

### 配置 TFT_eSPI 引脚与驱动
1. 关闭 IDE。打开 TFT_eSPI 库目录下的 `User_Setup.h`
   （默认 `C:\Users\你的用户名\Documents\Arduino\libraries\TFT_eSPI\User_Setup.h`）。
2. 用工程里的 `TFT_eSPI_User_Setup_ST7789.h` 内容整体替换它，保存。
3. **确认屏幕驱动芯片**：看屏幕背面 PCB 丝印
   - 印 `ST7789` → 保持默认 `#define ST7789_DRIVER`
   - 印 `GC9A01` → 改成 `#define GC9A01_DRIVER`
4. 重新打开 IDE。

## 四、烧录固件

- 工具 → 开发板：选 `NodeMCU 1.0 (ESP-12E Module)`
- 选对串口 → 点上传。
- 固件**不写死 WiFi**：首次启动（或无有效配置时）自动进入 AP 配网模式，WiFi / NAS 地址都在手机网页里填，保存后存入 Flash（EEPROM 模拟），掉电不丢。

### AP 配网操作

1. 板子上电进入配网：屏幕显示三步引导、热点名 `FNOS-Monitor` 和地址 `192.168.4.1`。
2. 手机 WiFi 列表连上热点 **FNOS-Monitor**（无密码）。
3. 连上后手机一般会**自动弹出配网页面**（强制门户）；没弹就手动打开 `http://192.168.4.1`：
   - WiFi 名称：下拉选扫描到的热点（必须 2.4GHz），也可直接在输入框手动填写
   - WiFi 密码、NAS 局域网 IP、NAS 端口（默认 5234）
4. 点「保存并连接」，板子自动连路由器 WiFi 并开始取数。
5. 以后要改 WiFi / NAS 地址：**长按 K2 约 1.5 秒**重新进配网模式。

> 配网数据存在 ESP8266 Flash（EEPROM 模拟）；想恢复出厂，烧录时在 IDE 工具菜单勾选「Erase Flash: Sketch + WiFi + EEPROM」，或重新擦除 Flash。

## 五、界面与按键

**第一屏**：浅米白底 2×2 马卡龙浅色圆角大卡（蓝/绿/粉/橙分色）；百分比指标画撑满卡片的空心环，标签与百分比落在环内；非百分比指标为居中粗体大数字，文字透明背景。

| 卡片 | 内容 | 样式 |
|---|---|---|
| CPU | 占用率 | 浅蓝卡，蓝环按占用率填充，标签/百分比在环内 |
| 内存 | 占用率 + 已用/总量(G) | 浅绿卡，绿环按占用率填充，标签/百分比在环内 |
| 网络 | 上行(黄橙) / 下行(绿) 左右同卡分栏 | 浅粉卡，纯大数字，无环 |
| 磁盘 | 占用率 + 已用/总量(G) | 浅橙卡，粉环按占用率填充 |

**第二屏**：温度（纯数字）、开机运行时长（纯数字）、负载（1 分钟主值大字 + 5/15 分钟副标）、交换分区（纯数字）。

| 按键 | 功能 |
|---|---|
| K1 | 上翻一页 |
| K2 | 下翻一页；长按 1.5 秒=进入 AP 配网模式 |
| K4 | 息屏 / 唤醒 |
| 屏上 K3 | 不接线（GPIO12 为 HSPI MISO，被屏幕 SPI 占用） |

> **中文显示**：依赖 `U8g2_for_TFT_eSPI` 库，固件顶部 `CN_FONT` 默认用文泉驿 `u8g2_font_wqy16_t_gb2312a`（GB2312 简体全集，约占 169KB Flash）。
>
> **ESP8266 内存补丁（已打）**：该库原版字体头只适配 AVR，在 ESP8266 上字体会被链进 RAM，报 `.rodata/.bss will not fit in region dram0_0_seg`。本工程已在库目录 `src/u8g2_fonts.h` 补了 ESP8266 分支——字体放进 Flash 段（`.irom.text`）、读取走 `pgm_read_byte_near`；原文件备份为同目录 `u8g2_fonts.h.bak`。**如果以后在库管理器重装/更新了这个库，需要重新打一遍这个补丁**。
>
> - 仍报 **RAM 不足**（`dram0_0_seg` / `.bss` 装不下）：先确认补丁没被库更新覆盖；再把 `CN_FONT` 换成 `u8g2_font_wqy16_t_chinese2`（常用字子集，约 20KB）。
> - 报 **Flash 不足**（`region irom0` / text 溢出）：同样把 `CN_FONT` 换成 `chinese2`。
> - 源码须以 UTF-8 保存，否则中文会乱码。

## 六、排错清单

| 现象 | 排查 |
|---|---|
| 完全黑屏 | ① 接线/3.3V 是否接对；② 驱动芯片是否选对（ST7789/GC9A01）；③ `User_Setup.h` 是否替换并重启了 IDE；④ RES/DC 引脚 |
| 花屏/画面错位 | 驱动芯片不匹配，ST7789 ↔ GC9A01 互换试一次 |
| 反色（白底黑字） | User_Setup 取消注释 `#define TFT_INVERSION_ON` |
| 红蓝颜色颠倒 | 取消注释 `#define TFT_RGB_ORDER TFT_BGR` |
| 屏幕亮，但显示「暂无数据」 | 浏览器先访问 `http://NAS_IP:5234/status`；检查采集服务是否运行、IP/端口、防火墙放行 5234 |
| 中文显示成方块/乱码 | ① 确认已装 `U8g2_for_TFT_eSPI` 库；② 源码保存为 UTF-8；③ 个别生僻字缺字形时，把 `CN_FONT` 换成 `gb2312a` 全集 |
| WiFi 连不上 | 确认是 2.4GHz 热点（ESP8266 不支持 5G）；密码正确；信号距离；长按 K2 重进配网核对 |
| 连上后约 1 秒自动跳回配网 | **根因（串口实证）**：K3 原接 GPIO12，而 GPIO12 是 ESP8266 硬件 SPI 的 MISO 脚，被屏幕 SPI 接管、内部上拉失效，按键线浮空受干扰读成低电平，长按判定后进配网。串口表现：启动瞬间 `K3=1`，`tft.init()` 后变 `K3=0`；`K4=1` 全程高，与 K4 悬空无关。**已修复**：弃用 GPIO12，配网改绑 K2 长按 1.5 秒，按键只用 GPIO5/4/16 三个安全脚。若仍异常，看 `[KEY] 电平` 与 `[AP] 进入配网，原因:`；`STA 连接失败`/`掉线超时`=信号或 NAS 不通；`启动无配置`/日志重刷=崩溃重启，看 `[BOOT] 复位原因`、`[FETCH] heap` |
| 配网页打不开 | 手机确认已连上 `FNOS-Monitor` 热点（不是家里路由器）；浏览器手动输 `192.168.4.1`；关掉手机移动数据，避免自动切回蜂窝 |
| 按键没反应 | 核对 K1/K2/K4 接线 GPIO 与固件 `K1_PIN/K2_PIN/K4_PIN` 一致；按键另一端是否共地 |
| 温度显示 `--` | 主板无 thermal_zone 驱动，属正常，不影响其他指标 |
| 磁盘只统计了系统盘 | NAS 端 `EXTRA_DISK_PATHS` 加上数据卷挂载点（先 `df -h` 查看） |

## 七、可选调整

- **刷新频率**：固件 `REFRESH_MS`；NAS 端采样间隔 `SAMPLE_INTERVAL`。
- **多块硬盘/目录**：NAS 端 `EXTRA_DISK_PATHS` 列表追加挂载点。
- **按键引脚**：固件顶部 `K1_PIN~K4_PIN`，改线后同步修改。
- **配网热点名 / 默认端口**：固件顶部 `AP_SSID`、`DEF_PORT`。
