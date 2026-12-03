# NAS 端采集服务安装（飞牛 fnOS）

## 1. 开启 SSH
飞牛管理后台 → **系统设置 → SSH**，打开 SSH 开关，并打开「管理员权限 / 允许管理员登录」。
在电脑上用 SSH 连接（默认端口 22）：

```bash
ssh 管理员账号@飞牛IP -p 22
```

## 2. 上传脚本
把本目录的 `fnos_status.py` 上传到 NAS 的 `/opt/fnos-collector/`：

```bash
sudo mkdir -p /opt/fnos-collector
sudo nano /opt/fnos-collector/fnos_status.py   # 把脚本内容粘贴进去，Ctrl+O 保存，Ctrl+X 退出
```

> 也可以用 WinSCP / FileZilla（SFTP，端口 22）直接拖拽上传。

## 3. 先手动跑起来验证
```bash
sudo python3 /opt/fnos-collector/fnos_status.py
```
另一台同局域网电脑浏览器访问：

```
http://飞牛IP:5234/status
```

能看到一段 JSON（cpu_usage / mem_usage / disk_used_pct / net_rx_kb 等）即成功。
按 `Ctrl+C` 停止，继续下一步做成开机自启。

## 4. 注册 systemd 开机自启
上传 `fnos-collector.service` 到 `/etc/systemd/system/`，然后：

```bash
sudo systemctl daemon-reload
sudo systemctl enable fnos-collector
sudo systemctl start fnos-collector
sudo systemctl status fnos-collector      # 看到 active (running) 即正常
```

查看日志：

```bash
journalctl -u fnos-collector -f
```

## 5. 放行防火墙（如访问不到）
fnOS/Debian 默认防火墙若拦截，放行 5234 端口：

```bash
sudo ufw allow 5234/tcp
# 若用 firewalld：
# sudo firewall-cmd --add-port=5234/tcp --permanent && sudo firewall-cmd --reload
```

## 6. 常见调整（改 `fnos_status.py` 顶部 CONFIG）
- **改端口**：`LISTEN_PORT = 5234`
- **磁盘统计数据卷**：先 `df -h` 看挂载点（如 `/vol1`），改成：
  ```python
  DISK_PATHS = ["/", "/vol1"]
  ```
- **温度为空**：部分 x86 主板无 thermal_zone 驱动，`cpu_temp` 会返回 `null`，屏幕显示 `--`；不影响其他指标。
- 改完重启服务：`sudo systemctl restart fnos-collector`

## 7. 返回数据格式（ESP8266 按此解析）
```json
{
  "hostname": "XIANG-FN",
  "cpu_usage": 23.5,
  "cpu_temp": 41.0,
  "mem_used_mb": 2763.0,
  "mem_total_mb": 7965.0,
  "mem_usage": 34.7,
  "disk_used_pct": 52.1,
  "disk_used_gb": 1280.0,
  "disk_total_gb": 2458.0,
  "uptime_sec": 98765,
  "net_rx_kb": 128.0,
  "net_tx_kb": 10.2,
  "ts": 1732960000
}
```
> 数值为 `null` 表示该项采集失败，屏幕显示 `--`。
