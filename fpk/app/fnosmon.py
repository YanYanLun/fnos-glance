#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
fnOS 监控服务（FPK Native 应用版）
- /status  : JSON 数据，供 ESP8266 屏幕拉取
- /        : 浏览器状态网页，桌面图标点开查看

仅用 Python3 标准库；端口读环境变量 TRIM_SERVICE_PORT，默认 5234。
"""

import glob
import json
import os
import shutil
import socket
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

# ============================ CONFIG ============================
LISTEN_HOST = "0.0.0.0"
LISTEN_PORT = int(os.environ.get("TRIM_SERVICE_PORT", "5234"))
SAMPLE_INTERVAL = 2.0
# 额外强制纳入统计的磁盘挂载点（/proc/mounts 里识别不到时手动补）
EXTRA_DISK_PATHS = []
# 视为本地数据盘的文件系统类型
LOCAL_FSTYPES = {
    "ext2", "ext3", "ext4", "btrfs", "xfs", "f2fs", "vfat",
    "ntfs", "ntfs3", "exfat", "zfs", "hfsplus", "udf",
}
# ================================================================

_lock = threading.Lock()
_status = {
    "hostname": socket.gethostname(),
    "kernel": None,
    "cpu_usage": None,
    "cpu_temp": None,
    "load1": None,
    "load5": None,
    "load15": None,
    "mem_used_mb": None,
    "mem_total_mb": None,
    "mem_usage": None,
    "swap_used_mb": None,
    "swap_total_mb": None,
    # 兼容字段：第一块盘（ESP8266 固件仍读这几个）
    "disk_used_pct": None,
    "disk_used_gb": None,
    "disk_total_gb": None,
    # 全部磁盘/卷列表
    "disks": [],
    "uptime_sec": None,
    "net_rx_kb": None,
    "net_tx_kb": None,
    "ts": 0,
}


def _read_cpu_stat():
    with open("/proc/stat", "r") as f:
        parts = f.readline().split()
    vals = list(map(int, parts[1:]))
    idle = vals[3] + vals[4]
    return sum(vals), idle


def _read_mem():
    info = {}
    with open("/proc/meminfo", "r") as f:
        for line in f:
            k, _, v = line.partition(":")
            info[k] = int(v.strip().split()[0]) * 1024
    total = info.get("MemTotal", 0)
    avail = info.get("MemAvailable")
    if avail is None:
        avail = info.get("MemFree", 0) + info.get("Buffers", 0) + info.get("Cached", 0)
    used = max(total - avail, 0)
    swap_total = info.get("SwapTotal", 0)
    swap_free = info.get("SwapFree", 0)
    swap_used = max(swap_total - swap_free, 0)
    return used, total, swap_used, swap_total


def _read_loadavg():
    try:
        with open("/proc/loadavg", "r") as f:
            parts = f.readline().split()
        return float(parts[0]), float(parts[1]), float(parts[2])
    except (OSError, ValueError, IndexError):
        return None, None, None


def _read_kernel():
    try:
        return os.uname().release
    except (AttributeError, OSError):
        try:
            with open("/proc/version", "r") as f:
                return f.readline().split()[2]
        except OSError:
            return None


def _df_map():
    """一次 df 取全部挂载点用量，带 5 秒超时。

    不用 shutil.disk_usage：底层 statvfs 在掉盘 / 网络挂载 / 休眠硬盘上会无限期
    阻塞，一卡就把整个采样线程钉死，表现为"数据不动了但进程还在"。
    """
    rows = {}
    try:
        out = subprocess.run(["df", "-P", "-B1"], capture_output=True,
                             text=True, errors="replace", timeout=5).stdout
        for line in out.splitlines()[1:]:
            p = line.split()
            if len(p) < 6:
                continue
            try:
                rows[" ".join(p[5:])] = (int(p[1]), int(p[2]), int(p[3]))
            except ValueError:
                continue
    except (OSError, subprocess.SubprocessError):
        pass
    return rows


def _list_disks():
    """解析 /proc/mounts，返回本地真实磁盘/卷用量列表。"""
    mounts = []
    seen = set()
    try:
        with open("/proc/mounts", "r") as f:
            for line in f:
                parts = line.split()
                if len(parts) < 3:
                    continue
                dev, mnt, fstype = parts[0], parts[1].replace("\\040", " "), parts[2]
                if not dev.startswith("/dev/"):
                    continue
                if fstype not in LOCAL_FSTYPES:
                    continue
                if mnt in seen:
                    continue
                seen.add(mnt)
                mounts.append((mnt, fstype))
    except OSError:
        pass

    for p in EXTRA_DISK_PATHS:
        if p not in seen:
            seen.add(p)
            mounts.append((p, "ext4"))

    dfm = _df_map()
    disks = []
    for mnt, fstype in mounts:
        try:
            if mnt in dfm:
                total, used, free = dfm[mnt]
            else:
                du = shutil.disk_usage(mnt)
                total, used, free = du.total, du.used, du.free
            if total <= 0:
                continue
            disks.append({
                "mount": mnt,
                "fstype": fstype,
                "pct": round(used / total * 100, 1),
                "used_gb": round(used / 1024**3, 1),
                "total_gb": round(total / 1024**3, 1),
                "avail_gb": round(free / 1024**3, 1),
            })
        except OSError:
            continue
    return disks


def _read_temp():
    temps = []
    for z in glob.glob("/sys/class/thermal/thermal_zone*/temp"):
        try:
            with open(z, "r") as f:
                temps.append(int(f.read().strip()) / 1000.0)
        except (OSError, ValueError):
            pass
    return round(max(temps), 1) if temps else None


def _read_net():
    rx = tx = 0
    with open("/proc/net/dev", "r") as f:
        for line in f:
            if ":" not in line:
                continue
            iface, rest = line.split(":", 1)
            if iface.strip() == "lo":
                continue
            cols = rest.split()
            rx += int(cols[0])
            tx += int(cols[8])
    return rx, tx


def _read_uptime():
    with open("/proc/uptime", "r") as f:
        return float(f.readline().split()[0])


def sampler():
    # 初始化也要容错：这里抛一次异常，采样线程就永久退出，表现为"数据不更新"
    while True:
        try:
            prev_total, prev_idle = _read_cpu_stat()
            prev_rx, prev_tx = _read_net()
            break
        except Exception as e:
            print("[sampler] 初始化失败: %s，1 秒后重试" % e, flush=True)
            time.sleep(1)
    prev_ts = time.time()

    while True:
        time.sleep(SAMPLE_INTERVAL)
        t0 = time.time()
        try:
            total, idle = _read_cpu_stat()
            d_total = total - prev_total
            d_idle = idle - prev_idle
            cpu = 0.0 if d_total <= 0 else max(0.0, min(100.0, 100 * (1 - d_idle / d_total)))
            prev_total, prev_idle = total, idle

            used, mem_total, swap_used, swap_total = _read_mem()
            mem = 0.0 if mem_total <= 0 else used / mem_total * 100
            load1, load5, load15 = _read_loadavg()
            disks = _list_disks()
            uptime = _read_uptime()

            # 兼容字段：取根分区，否则第一块盘
            root = next((d for d in disks if d["mount"] == "/"), disks[0] if disks else None)

            rx, tx = _read_net()
            now = time.time()
            dt = max(now - prev_ts, 1e-6)
            rx_kb = (rx - prev_rx) / 1024 / dt
            tx_kb = (tx - prev_tx) / 1024 / dt
            prev_rx, prev_tx, prev_ts = rx, tx, now

            with _lock:
                _status.update({
                    "kernel": _read_kernel(),
                    "cpu_usage": round(cpu, 1),
                    "cpu_temp": _read_temp(),
                    "load1": load1, "load5": load5, "load15": load15,
                    "mem_used_mb": round(used / 1024**2, 1),
                    "mem_total_mb": round(mem_total / 1024**2, 1),
                    "mem_usage": round(mem, 1),
                    "swap_used_mb": round(swap_used / 1024**2, 1),
                    "swap_total_mb": round(swap_total / 1024**2, 1),
                    "disks": disks,
                    "disk_used_pct": root["pct"] if root else None,
                    "disk_used_gb": root["used_gb"] if root else None,
                    "disk_total_gb": root["total_gb"] if root else None,
                    "uptime_sec": int(uptime),
                    "net_rx_kb": round(max(rx_kb, 0), 1),
                    "net_tx_kb": round(max(tx_kb, 0), 1),
                    "ts": int(now),
                })
        except Exception as e:
            print("[sampler] %s" % e, flush=True)
        cost = time.time() - t0
        if cost > 5:
            print("[sampler] 单次采样耗时 %.1fs，检查是否有磁盘/挂载点响应慢" % cost, flush=True)


INDEX_HTML = """<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>NAS 监控</title>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; }
  body { background:#0e1116; color:#e8e8e8; font-family:system-ui,-apple-system,"Microsoft YaHei",sans-serif; padding:18px; }
  h1 { font-size:18px; margin-bottom:4px; }
  .sub { color:#8a919c; font-size:13px; margin-bottom:16px; }
  .grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(160px,1fr)); gap:12px; }
  .card { background:#1a1f27; border-radius:14px; padding:14px; }
  .card.wide { grid-column:1 / -1; }
  .label { color:#8a919c; font-size:12px; margin-bottom:6px; }
  .val { font-size:26px; font-weight:700; }
  .small { color:#8a919c; font-size:12px; margin-top:4px; }
  .bar { height:8px; background:#2a2f38; border-radius:4px; margin-top:8px; overflow:hidden; }
  .bar > i { display:block; height:100%; border-radius:4px; }
  .yellow { color:#ffc800; } .green { color:#3ddc84; } .red { color:#ff5555; }
  .disk-row { padding:10px 0; }
  .disk-row + .disk-row { border-top:1px solid #262b33; }
  .disk-head { display:flex; justify-content:space-between; align-items:baseline; margin-bottom:4px; }
  .mount { font-size:13px; font-weight:600; }
  .disk-pct { font-size:14px; font-weight:700; }
  footer { margin-top:16px; color:#5c636e; font-size:12px; }
</style>
</head>
<body>
  <h1 id="host">NAS 监控</h1>
  <div class="sub" id="meta">--</div>
  <div class="grid">
    <div class="card">
      <div class="label">CPU 占用</div>
      <div class="val yellow" id="cpu">--</div>
      <div class="small" id="temp">温度 --</div>
      <div class="small" id="load">负载 --</div>
      <div class="bar"><i id="cpuBar"></i></div>
    </div>
    <div class="card">
      <div class="label">内存</div>
      <div class="val" id="mem">--</div>
      <div class="small" id="memDetail">--</div>
      <div class="small" id="swapDetail">Swap --</div>
      <div class="bar"><i id="memBar"></i></div>
    </div>
    <div class="card">
      <div class="label">网络</div>
      <div class="val green" id="rx">↓ --</div>
      <div class="small" id="tx">↑ --</div>
    </div>
    <div class="card wide">
      <div class="label">磁盘 / 卷</div>
      <div id="disks"></div>
    </div>
  </div>
  <footer>数据每 3 秒刷新 · ESP8266 接口：/status</footer>
<script>
function bar(pct){ if(pct==null) return {w:0,c:"#5c636e"};
  var c = pct>=85?"#ff5555":pct>=60?"#ffc800":"#3ddc84";
  return {w:Math.min(pct,100)+"%", c:c}; }
function net(k){ if(k==null) return "--"; return k>=1024?(k/1024).toFixed(1)+" MB/s":Math.round(k)+" KB/s"; }
function up(s){ if(s==null) return "--"; var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);
  return d>0?("Up "+d+"d "+String(h).padStart(2,'0')+":"+String(m).padStart(2,'0')):("Up "+String(h).padStart(2,'0')+":"+String(m).padStart(2,'0')); }
function gb(v){ return v==null?"--":v.toFixed(1); }
function renderDisks(list){
  var box=document.getElementById('disks');
  if(!list||!list.length){ box.innerHTML='<div class="small">未识别到磁盘</div>'; return; }
  box.innerHTML=list.map(function(d){
    var b=bar(d.pct);
    var col=d.pct>=85?"#ff5555":d.pct>=60?"#ffc800":"#3ddc84";
    return '<div class="disk-row">'+
      '<div class="disk-head"><span class="mount">'+d.mount+' <span class="small">('+d.fstype+')</span></span>'+
      '<span class="disk-pct" style="color:'+col+'">'+(d.pct==null?"--":d.pct.toFixed(1)+"%")+'</span></div>'+
      '<div class="bar"><i style="width:'+b.w+';background:'+b.c+'"></i></div>'+
      '<div class="small">已用 '+gb(d.used_gb)+' / '+gb(d.total_gb)+' GB · 可用 '+gb(d.avail_gb)+' GB</div>'+
    '</div>';
  }).join('');
}
function refresh(){
  fetch('/status').then(r=>r.json()).then(d=>{
    document.getElementById('host').textContent = d.hostname || 'NAS 监控';
    var meta=[up(d.uptime_sec)];
    if(d.kernel) meta.push('内核 '+d.kernel);
    document.getElementById('meta').textContent = meta.join(' · ');

    document.getElementById('cpu').textContent = d.cpu_usage==null?"--":d.cpu_usage.toFixed(1)+"%";
    document.getElementById('temp').textContent = "温度 "+(d.cpu_temp==null?"--":d.cpu_temp.toFixed(1)+"℃");
    document.getElementById('load').textContent = (d.load1==null)?"负载 --":("负载 "+d.load1.toFixed(2)+" / "+d.load5.toFixed(2)+" / "+d.load15.toFixed(2));
    var b=bar(d.cpu_usage); document.getElementById('cpuBar').style.width=b.w; document.getElementById('cpuBar').style.background=b.c;

    document.getElementById('mem').textContent = d.mem_usage==null?"--":d.mem_usage.toFixed(1)+"%";
    document.getElementById('memDetail').textContent = d.mem_used_mb==null?"--":(d.mem_used_mb/1024).toFixed(1)+" / "+(d.mem_total_mb/1024).toFixed(1)+" GB";
    document.getElementById('swapDetail').textContent = d.swap_total_mb>0?("Swap "+(d.swap_used_mb/1024).toFixed(1)+" / "+(d.swap_total_mb/1024).toFixed(1)+" GB"):"Swap 未启用";
    b=bar(d.mem_usage); document.getElementById('memBar').style.width=b.w; document.getElementById('memBar').style.background=b.c;

    renderDisks(d.disks);
    document.getElementById('rx').textContent = "↓ "+net(d.net_rx_kb);
    document.getElementById('tx').textContent = "↑ "+net(d.net_tx_kb);
  }).catch(()=>{});
}
refresh(); setInterval(refresh, 3000);
</script>
</body>
</html>"""


class Handler(BaseHTTPRequestHandler):
    # 单连接 8 秒读超时：客户端连上却不发请求（掉线的 ESP8266、被挂起的手机浏览器、
    # 端口探活工具）会在 8 秒后自动断开，不会永久占住一个连接。
    timeout = 8
    protocol_version = "HTTP/1.0"   # 每次响应后关闭连接，不玩 keep-alive

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, ctype, body):
        data = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        try:
            path = self.path.split("?")[0]
            if path == "/status":
                with _lock:
                    payload = json.dumps(_status, ensure_ascii=False)
                self._send(200, "application/json; charset=utf-8", payload)
            elif path in ("/", "/index.html"):
                self._send(200, "text/html; charset=utf-8", INDEX_HTML)
            else:
                self._send(404, "text/plain; charset=utf-8", "Not Found")
        except (BrokenPipeError, ConnectionResetError, socket.timeout):
            pass          # 客户端提前断开，正常现象
        except Exception as e:
            print("[http] %s: %s" % (self.path, e), flush=True)
        finally:
            self.close_connection = True


class MonServer(ThreadingHTTPServer):
    """每个连接一个线程，单个卡死的连接拖不垮整个服务。"""
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 128        # 默认只有 5，ESP8266 + 浏览器 + 探活很容易打满

    def handle_error(self, request, client_address):
        pass                        # 客户端异常静默，不刷日志


def main():
    threading.Thread(target=sampler, daemon=True).start()
    while True:
        try:
            server = MonServer((LISTEN_HOST, LISTEN_PORT), Handler)
            print("fnOS monitor on :%d (/, /status)" % LISTEN_PORT, flush=True)
            server.serve_forever(poll_interval=0.5)
        except KeyboardInterrupt:
            break
        except Exception as e:
            print("[server] %s，3 秒后重建监听" % e, flush=True)
            time.sleep(3)


if __name__ == "__main__":
    main()
