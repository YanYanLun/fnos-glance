#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
fnOS 状态采集服务（ESP8266 大屏监控后端）
- 只读本机 /proc、/sys、磁盘信息，不依赖 fnOS 私有接口
- 后台线程定时采样，HTTP 以 JSON 对外提供
- 仅用 Python3 标准库，fnOS（Debian）自带 python3 即可运行

监听端口与采集项可在下方 CONFIG 修改。
"""

import glob
import json
import os
import shutil
import socket
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

# ============================ CONFIG ============================
LISTEN_HOST = "0.0.0.0"      # 局域网内 ESP8266 能访问即可
LISTEN_PORT = 5234           # ESP8266 里要填的就是这个端口
SAMPLE_INTERVAL = 2.0        # 后台采样间隔（秒）
# 需要统计占用率的磁盘挂载点；fnOS 数据卷若挂在 /vol1 之类，按实际 df -h 结果追加
DISK_PATHS = ["/"]
# ================================================================

_lock = threading.Lock()
_status = {
    "hostname": socket.gethostname(),
    "cpu_usage": None,
    "cpu_temp": None,
    "mem_used_mb": None,
    "mem_total_mb": None,
    "mem_usage": None,
    "disk_used_pct": None,
    "disk_used_gb": None,
    "disk_total_gb": None,
    "uptime_sec": None,
    "net_rx_kb": None,
    "net_tx_kb": None,
    "ts": 0,
}


# ------------------------- 采样：CPU -------------------------
def _read_cpu_stat():
    """返回 (total, idle)，用于两次采样算占用率。"""
    with open("/proc/stat", "r") as f:
        parts = f.readline().split()
    vals = list(map(int, parts[1:]))
    idle = vals[3] + vals[4]  # idle + iowait
    return sum(vals), idle


# ------------------------- 采样：内存 -------------------------
def _read_mem():
    info = {}
    with open("/proc/meminfo", "r") as f:
        for line in f:
            k, _, v = line.partition(":")
            info[k] = int(v.strip().split()[0]) * 1024  # 转字节
    total = info.get("MemTotal", 0)
    avail = info.get("MemAvailable")
    if avail is None:
        avail = info.get("MemFree", 0) + info.get("Buffers", 0) + info.get("Cached", 0)
    used = max(total - avail, 0)
    return used, total


# ------------------------- 采样：磁盘 -------------------------
def _read_disk():
    # 合并所有配置挂载点的已用/总量（跨分区汇总）
    used = total = 0
    for p in DISK_PATHS:
        try:
            du = shutil.disk_usage(p)
            used += du.used
            total += du.total
        except OSError:
            continue
    if total <= 0:
        return None, None, None
    return used / total * 100, used / 1024**3, total / 1024**3


# ------------------------- 采样：温度 -------------------------
def _read_temp():
    temps = []
    for z in glob.glob("/sys/class/thermal/thermal_zone*/temp"):
        try:
            with open(z, "r") as f:
                t = int(f.read().strip()) / 1000.0
            temps.append(t)
        except (OSError, ValueError):
            pass
    return round(max(temps), 1) if temps else None


# ------------------------- 采样：网速 -------------------------
def _read_net():
    rx = tx = 0
    with open("/proc/net/dev", "r") as f:
        for line in f:
            if ":" not in line:
                continue
            iface, rest = line.split(":", 1)
            iface = iface.strip()
            if iface == "lo":
                continue
            cols = rest.split()
            rx += int(cols[0])
            tx += int(cols[8])
    return rx, tx


def _read_uptime():
    with open("/proc/uptime", "r") as f:
        return float(f.readline().split()[0])


def sampler():
    """后台定时采样，CPU/网速需要两次采样差值。"""
    prev_total, prev_idle = _read_cpu_stat()
    prev_rx, prev_tx = _read_net()
    prev_ts = time.time()

    while True:
        time.sleep(SAMPLE_INTERVAL)
        try:
            total, idle = _read_cpu_stat()
            d_total = total - prev_total
            d_idle = idle - prev_idle
            cpu_usage = 0.0 if d_total <= 0 else max(0.0, min(100.0, 100 * (1 - d_idle / d_total)))
            prev_total, prev_idle = total, idle

            used, mem_total = _read_mem()
            mem_usage = 0.0 if mem_total <= 0 else used / mem_total * 100

            disk_pct, disk_used_gb, disk_total_gb = _read_disk()
            temp = _read_temp()
            uptime = _read_uptime()

            rx, tx = _read_net()
            now = time.time()
            dt = max(now - prev_ts, 1e-6)
            rx_kb = (rx - prev_rx) / 1024 / dt
            tx_kb = (tx - prev_tx) / 1024 / dt
            prev_rx, prev_tx, prev_ts = rx, tx, now

            with _lock:
                _status.update({
                    "cpu_usage": round(cpu_usage, 1),
                    "cpu_temp": temp,
                    "mem_used_mb": round(used / 1024**2, 1),
                    "mem_total_mb": round(mem_total / 1024**2, 1),
                    "mem_usage": round(mem_usage, 1),
                    "disk_used_pct": round(disk_pct, 1) if disk_pct is not None else None,
                    "disk_used_gb": round(disk_used_gb, 1) if disk_used_gb is not None else None,
                    "disk_total_gb": round(disk_total_gb, 1) if disk_total_gb is not None else None,
                    "uptime_sec": int(uptime),
                    "net_rx_kb": round(max(rx_kb, 0), 1),
                    "net_tx_kb": round(max(tx_kb, 0), 1),
                    "ts": int(now),
                })
        except Exception as e:  # 采样失败不退出，下一轮重试
            print("[sampler] %s" % e, flush=True)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass  # 静默访问日志

    def do_GET(self):
        if self.path.split("?")[0] in ("/status", "/status.json", "/"):
            body = json.dumps(_status, ensure_ascii=False).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()


def main():
    threading.Thread(target=sampler, daemon=True).start()
    server = HTTPServer((LISTEN_HOST, LISTEN_PORT), Handler)
    print("fnOS collector on http://%s:%d/status" % (LISTEN_HOST, LISTEN_PORT), flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
