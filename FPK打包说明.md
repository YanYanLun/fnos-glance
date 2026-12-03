# 把监控后端打包成飞牛 FPK 应用

`fpk/` 是一个 fnOS 第三方 Native 应用包：安装后进应用中心、桌面出「NAS 监控」图标，系统托管启停与开机自启；根路径是状态网页，`/status` 是给 ESP8266 的 JSON 接口。

## 监控指标

| 类别 | 指标 |
|---|---|
| CPU | 占用率、核心/整机温度、1 / 5 / 15 分钟负载 |
| 内存 | 已用 / 总量、占用率、Swap 用量 |
| 磁盘 | 自动识别所有本地卷：挂载点、文件系统、占用率、已用 / 总量 / 可用空间 |
| 网络 | 实时上行 / 下行带宽 |
| 系统 | 主机名、内核版本、运行时长 |

> 网页展示全部指标；ESP8266 屏幕受限于尺寸，仍显示 CPU / 内存 / 首块磁盘 / 网速等关键项。

## 目录结构

```
fpk/
├── manifest                    应用身份/端口/桌面入口声明
├── ICON.PNG                    64×64 图标
├── ICON_256.PNG                256×256 图标
├── config/
│   ├── privilege               运行权限声明（package 用户）
│   └── resource                共享资源声明（本应用为空）
├── cmd/
│   ├── main                    启停/状态检查（start / stop / status）
│   ├── install_init / install_callback
│   ├── uninstall_init / uninstall_callback
│   ├── upgrade_init / upgrade_callback
│   └── config_init / config_callback
└── app/
    ├── fnosmon.py              采集服务（网页 + /status JSON）
    └── ui/
        ├── config              桌面图标入口（打开网页）
        └── images/
            ├── icon-64.png
            └── icon-256.png
```

> 说明：本包不需要 `wizard/` 目录（官方 `fnpack create` 模板也不生成）；不要往里放空 JSON，否则校验会报 JSON 格式错误。

---

## 推荐：在飞牛 NAS（Linux）上打包

Windows 版 fnpack 在本机打包时，校验能通过，但压缩落地阶段报 `sync ... Access is denied`，官方空白模板同样复现，判断是本机安全软件/系统拦截了未签名程序写包。**直接在 NAS 的 Linux 环境打包最稳**，步骤如下。

### 1. 开启 NAS 的 SSH
飞牛管理后台 → **系统设置 → SSH**，打开 SSH 并允许管理员登录。

### 2. 把 fpk 源码传到 NAS
在电脑 PowerShell 里执行（把 `管理员@飞牛IP` 换成实际账号和 IP），把整个 `fpk` 目录传到 NAS 的 `/tmp/`：

```powershell
scp -r D:\Arduino\PCNet\fpk 管理员@飞牛IP:/tmp/
```

> 也可用 WinSCP / FileZilla（SFTP，端口 22）把 `D:\Arduino\PCNet\fpk` 整个拖拽到 NAS 的 `/tmp/` 下。

### 3. SSH 登录 NAS，安装 Linux 版 fnpack
```bash
ssh 管理员@飞牛IP

# 下载 Linux x86 版打包工具（ARM 设备把地址里的 linux-amd64 换成 linux-arm）
sudo wget -O /usr/local/bin/fnpack https://static2.fnnas.com/fnpack/fnpack-1.3.3-linux-amd64
sudo chmod +x /usr/local/bin/fnpack
fnpack --help      # 能打印 Usage 即安装成功
```

### 4. 加执行权限并打包
```bash
chmod +x /tmp/fpk/cmd/*
cd /tmp
fnpack build -d ./fpk --nosign
```

- `--nosign`：本地自用免签名；上架应用中心才需要开发者证书签名。
- 打包通过后，在 `/tmp/` 同级生成 `com.xiang.fnosmon.fpk`。

### 5. 安装到飞牛
在飞牛文件管理器找到 `/tmp/com.xiang.fnosmon.fpk`，双击安装；或 **应用中心 → 手动安装** 选中该包。装完桌面出现「NAS 监控」图标。

### 6. 验证
- 点桌面图标：浏览器打开状态网页（CPU/内存/磁盘/负载/Swap/网速，3 秒自动刷新）。
- ESP8266 仍访问 `http://飞牛IP:5234/status`，数据格式不变，**固件不用改**。

## 改了代码后如何重新打包（升级安装）

1. 电脑上改完 `fpk/` 里的文件，重新传到 NAS 覆盖 `/tmp/fpk`：
   ```powershell
   scp -r D:\Arduino\PCNet\fpk 管理员@飞牛IP:/tmp/
   ```
2. SSH 进 NAS 重新打包：
   ```bash
   chmod +x /tmp/fpk/cmd/*
   cd /tmp && fnpack build -d ./fpk --nosign
   ```
3. 应用中心 → 手动安装，选新生成的 `com.xiang.fnosmon.fpk` 覆盖安装。
   - 若提示版本相同无法覆盖，先把 `manifest` 里 `version=1.0.0` 往上加一位（如 `1.0.1`）再打包。
   - 升级保留旧的数据目录，应用自动重启，浏览器刷新网页即可。
4. 只改了 NAS 端（指标/端口在服务侧），**固件不用重刷**；只有改了固件里的 `NAS_HOST`/`NAS_PORT` 才需要重新烧录屏幕。

---

## 备选：在 Windows 上打包（本机当前被拦）

工具已下载为 `D:\Arduino\PCNet\fnpack.exe`（由 `fnpack-1.3.3-windows-amd64` 复制加后缀）。正常流程：

```powershell
cd D:\Arduino\PCNet
.\fnpack.exe build -d .\fpk --nosign
```

若仍报 `sync ... Access is denied`，可依次尝试：
1. 把打包目录（`D:\Arduino\PCNet` 和系统 Temp）加入 **Windows 安全中心 → 病毒和威胁防护 → 排除项**，或临时关闭实时保护后重试；
2. 用管理员身份运行 PowerShell 再执行打包；
3. 仍失败就走上面的 NAS Linux 打包方案。

### 应急：手工 tar 打包（本机已验证可用）

`fnpack` 会先打印 `Verifying files...`，说明目录结构校验是通过的；真正失败的是最后压缩落地那一步（`sync ... Access is denied`）。既然校验已过，直接用脚本构造等价归档即可：

```powershell
cd D:\Arduino\PCNet
python make_fpk.py fpk com.xiang.fnosmon_1.0.2.fpk
```

脚本做三件事，都是 `fnpack` 本来会做的：

- **`app/` 目录必须压成 `app.tgz`**，包里不能出现 `app/` 目录；`app.tgz` 内部直接是 `fnosmon.py`、`ui/`，不能再套一层 `app/`。安装器只认 `app.tgz`，缺了就报「解压app.tgz失败」。
- `manifest`、`ICON.PNG`、`ICON_256.PNG` 放在包根，`cmd/`、`config/` 保持目录形式不压缩；
- 权限写死（`cmd/*`、`app.tgz` 内主程序 755，其余 644），属主统一 `root:root`。

包结构必须是这样：

```
com.xiang.fnosmon.fpk          (tar.gz)
├── manifest
├── ICON.PNG
├── ICON_256.PNG
├── app.tgz                    ← fnosmon.py / ui/ 在 tgz 根
├── cmd/                       ← 目录
│   ├── main  等
└── config/                    ← 目录
    ├── privilege
    └── resource
```

产出的 `.fpk` 结构等价，应用中心「手动安装」直接选中即可。

---

## 版本记录

| 版本 | 变更 |
|---|---|
| 1.0.5 | 应用图标换为用户自制的圆角版（透明四角，PNG32），由 256 直接缩出 64，同步替换 4 个图标位 |
| 1.0.4 | 应用图标改浅色版（白蓝渐变底 + 蓝绿环 + 深靛蓝波形），按图形实际位置取景居中后重出 256 / 64 两档，同步替换 4 个图标位 |
| 1.0.3 | 重设计应用图标（深色渐变底 + 青绿仪表环 + 白色流量波形），同步替换 4 个图标位 |
| 1.0.2 | 修 `HTTPServer` 单线程 + backlog 5 + 无读超时导致的运行一段时间后服务假死（进程在、5234 不响应）；磁盘用量改用 `df` 带超时，避免掉盘把采样线程卡住；采样线程初始化加重试；`cmd/main` 增加端口就绪检测、残留进程清理、日志轮转 |
| 1.0.1 | 多硬盘 / 负载 / Swap / 内核；端口改 5234 |

---

## 配置项说明

| 位置 | 作用 |
|---|---|
| `manifest` 的 `service_port` | 服务端口（默认 5234），需与 `app/ui/config` 的 `port`、ESP8266 固件 `NAS_PORT` 三处一致 |
| `app/fnosmon.py` 顶部 `EXTRA_DISK_PATHS` | 自动识别 `/proc/mounts` 里的本地卷；识别不到的挂载点在这里手动补上（先 `df -h` 查看） |
| `config/privilege` | 默认 `run-as: package` 专用用户运行；温度读不到见排错 |

## 调试

- **手动跑服务验证**（SSH 进 NAS）：
  ```bash
  python3 /tmp/fpk/app/fnosmon.py
  # 浏览器访问 http://飞牛IP:5234/status 看 JSON，http://飞牛IP:5234/ 看网页
  ```
- **应用日志**：安装后运行日志在应用数据目录 `app.log`（`$TRIM_PKGVAR/app.log`）；启停状态由 `cmd/main` 的 `status` 返回码上报。
- **端口被占用**：改 `manifest` 的 `service_port` 和 `app/ui/config` 的 `port`，同时改固件 `NAS_PORT`，重新打包。

## 排错

| 现象 | 处理 |
|---|---|
| 打包校验报某个文件 JSON 错误 | 检查 `config/privilege`、`config/resource`、`app/ui/config` 是合法 JSON；不要保留空的 `wizard/` 目录 |
| 安装报错 / 装不上 | 重新 `fnpack build` 看校验提示；确认两个图标齐全、`app/`、`cmd/`、`app/ui/` 都在 |
| 安装后点图标打不开网页 | 确认应用已启动（应用中心有运行状态）；端口没被占用；浏览器直接访问 `http://飞牛IP:5234/` 验证 |
| 温度显示 `--` | 专用用户读不到 `/sys/class/thermal`：把 `config/privilege` 改为 `{"defaults":{"run-as":"root"}}`（**不要**写 username/groupname=root，避免创建用户冲突），重新打包 |
| 提示找不到 python3 | fnOS 一般自带 python3；若精简过系统，先装 python3，或改用 Docker 模板 |
| 脚本执行权限丢失 | Linux 打包前 `chmod +x fpk/cmd/*`；`cmd/main` 必须是 LF 换行（本骨架已处理） |
| 桌面图标不显示 | 检查 `manifest` 的 `desktop_uidir=ui`、`desktop_applaunchname` 与 `app/ui/config` 里的 key 一致；`app/ui/images/` 下两张图都在 |

## 说明

- fnOS **未开放第三方原生桌面卡片**，本应用是「桌面图标 + 直开网页」形态，做不成系统自带那种常驻桌面小卡片。
- 旧的 systemd 方案（`../nas_collector/`）保留作备选，二选一，不要同时启动两个 5234 服务。
