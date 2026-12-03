# -*- coding: utf-8 -*-
"""把 fpk 源码目录打成飞牛 FPK 包。

FPK 的正确结构（与 fnpack 产物一致）：

    com.xiang.fnosmon.fpk        外层 tar.gz
    ├── manifest
    ├── ICON.PNG
    ├── ICON_256.PNG
    ├── app.tgz                  ← 应用本体，app/ 目录内容压在 tgz 根
    ├── cmd/                     ← 目录形式，不压缩
    └── config/                  ← 目录形式，不压缩

安装器会解压 app.tgz 到 @appcenter/<appname>/，所以包里**不能有 app/ 目录**，
否则报「解压app.tgz失败」。

Windows 本机 fnpack 会卡在压缩落盘（Access is denied），这里手工构造等价归档：
- Unix 权限写死（cmd/* 与 app.tgz 内的主程序 755，其余 644）
- uid/gid 归零、属主 root
"""
import os
import sys
import tarfile

src = sys.argv[1]                      # fpk 源码目录
out = sys.argv[2]                      # 输出 .fpk
work = sys.argv[3] if len(sys.argv) > 3 else os.path.dirname(out)


def _ti(tf, full, arc, mode):
    ti = tf.gettarinfo(full, arcname=arc)
    ti.mode = mode
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = "root"
    return ti


def add_tree(tf, base, prefix, is_exec):
    """递归加入目录树。prefix 为空表示内容放根。"""
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames.sort()
        filenames.sort()
        rel = os.path.relpath(dirpath, base).replace(os.sep, "/")
        arc_dir = prefix if rel == "." else (prefix + "/" + rel if prefix else rel)
        if arc_dir:
            tf.addfile(_ti(tf, dirpath, arc_dir, 0o755))
        for fn in filenames:
            full = os.path.join(dirpath, fn)
            relf = os.path.relpath(full, base).replace(os.sep, "/")
            arc = (prefix + "/" + relf) if prefix else relf
            with open(full, "rb") as fh:
                tf.addfile(_ti(tf, full, arc, 0o755 if is_exec(relf) else 0o644), fh)


# ---------- 1. 内层 app.tgz：app/ 的内容放在 tgz 根 ----------
app_dir = os.path.join(src, "app")
app_tgz = os.path.join(work, "app.tgz")
with tarfile.open(app_tgz, "w:gz", compresslevel=9) as tf:
    add_tree(tf, app_dir, "", lambda rel: rel == "fnosmon.py")

# ---------- 2. 外层 .fpk ----------
n = 0
with tarfile.open(out, "w:gz", compresslevel=9) as tf:
    for name in ("manifest", "ICON.PNG", "ICON_256.PNG"):
        full = os.path.join(src, name)
        tf.addfile(_ti(tf, full, name, 0o644), open(full, "rb"))
        n += 1

    tf.addfile(_ti(tf, app_tgz, "app.tgz", 0o644), open(app_tgz, "rb"))
    n += 1

    add_tree(tf, os.path.join(src, "cmd"), "cmd", lambda rel: True)      # 生命周期脚本都要可执行
    add_tree(tf, os.path.join(src, "config"), "config", lambda rel: False)

    for dirpath, _dn, filenames in os.walk(os.path.join(src, "cmd")):
        n += len(filenames)
    for dirpath, _dn, filenames in os.walk(os.path.join(src, "config")):
        n += len(filenames)

print("app.tgz: %.1f KB" % (os.path.getsize(app_tgz) / 1024.0))
print("FPK   : %s  %.1f KB  文件 %d 个" % (out, os.path.getsize(out) / 1024.0, n))