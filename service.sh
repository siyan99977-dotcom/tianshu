#!/system/bin/sh
# 天枢 守护进程：常驻采样
MODDIR=${0%/*}
DATA=/data/adb/tianshu
mkdir -p "$DATA"
chmod 700 "$DATA" 2>/dev/null

# 清理上一实例
[ -f "$DATA/tianshu.pid" ] && kill "$(cat "$DATA/tianshu.pid")" 2>/dev/null
echo $$ > "$DATA/tianshu.pid"

# 等系统起来
n=0
while [ "$(getprop sys.boot_completed)" != "1" ] && [ $n -lt 60 ]; do sleep 3; n=$((n+1)); done
sleep 8

: > "$DATA/daemon.log"
echo "$(date '+%F %T') 天枢 daemon start pid=$$" >> "$DATA/daemon.log"

# 物理按键守护
if [ -x "$MODDIR/bin/tianshu-key" ]; then
  "$MODDIR/bin/tianshu-key" >/dev/null 2>&1 &
  echo "$(date '+%F %T') key daemon started" >> "$DATA/daemon.log"
fi

# 本地控制服务（面板操作通道，仅回环）
if [ -x "$MODDIR/bin/tianshu-ctrl" ]; then
  "$MODDIR/bin/tianshu-ctrl" 47190 >/dev/null 2>&1 &
  echo "$(date '+%F %T') ctrl listening 127.0.0.1:47190" >> "$DATA/daemon.log"
fi

TICK=0
while true; do
  /system/bin/sh "$MODDIR/bin/tianshu-core" >> "$DATA/daemon.log" 2>&1
  TICK=$((TICK+6))
  if [ "$TICK" -ge 60 ]; then
    /system/bin/sh "$MODDIR/bin/tianshu-mods" scan >/dev/null 2>&1
    TICK=0
  fi
  IV=5
  [ -f "$DATA/config.conf" ] && IV=$(sed -n 's/^INTERVAL=//p' "$DATA/config.conf" | tr -d '\r' | tail -1)
  case "$IV" in ''|*[!0-9]*) IV=5 ;; esac
  [ "$IV" -lt 2 ] && IV=2
  [ "$IV" -gt 120 ] && IV=120
  sleep "$IV"
done
