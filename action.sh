#!/system/bin/sh
# Magisk/KernelSU「操作」按钮：跑一次即时面板
MODDIR=${0%/*}
exec /system/bin/sh "$MODDIR/bin/tianshu" status
