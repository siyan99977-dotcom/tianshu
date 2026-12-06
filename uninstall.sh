#!/system/bin/sh
# 卸载时清理守护进程与数据
[ -f /data/adb/tianshu/tianshu.pid ] && kill "$(cat /data/adb/tianshu/tianshu.pid)" 2>/dev/null
for p in $(ps -eo pid,comm 2>/dev/null | awk '$2=="tianshu-ctrl"{print $1}'); do kill "$p" 2>/dev/null; done
rm -rf /data/adb/tianshu
