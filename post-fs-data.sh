#!/system/bin/sh
MODDIR=${0%/*}
DATA=/data/adb/tianshu
mkdir -p "$DATA"
[ -f "$DATA/config.conf" ] || cp "$MODDIR/bin/default.conf" "$DATA/config.conf" 2>/dev/null
chmod 700 "$DATA"
