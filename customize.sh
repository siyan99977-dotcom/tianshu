#!/system/bin/sh
# 天枢 安装脚本
SKIPUNZIP=0

command -v ui_print >/dev/null 2>&1 || ui_print() { echo "$1"; }
command -v abort >/dev/null 2>&1 || abort() { echo "! $1"; exit 1; }

ui_print " "
ui_print "  ┌─ 天 枢 ── T I A N S H U ─┐"
ui_print " "
ui_print "- 状态源: /sys/class/{thermal,power_supply,cpu} /proc"
ui_print "- 数据目录: /data/adb/tianshu"
ui_print "- 面板: 模块页面 (WebUI) 或命令行 tianshu"

DATA=/data/adb/tianshu
mkdir -p "$DATA"
[ -f "$DATA/config.conf" ] || cp "$MODPATH/bin/default.conf" "$DATA/config.conf"
chmod 700 "$DATA"

# 权限
command -v set_perm_recursive >/dev/null 2>&1 && {
  set_perm_recursive "$MODPATH" 0 0 0755 0644
  set_perm "$MODPATH/bin/tianshu-core" 0 0 0755
  set_perm "$MODPATH/bin/tianshu"   0 0 0755
  set_perm "$MODPATH/service.sh"     0 0 0755
  set_perm "$MODPATH/post-fs-data.sh" 0 0 0755
  set_perm "$MODPATH/action.sh"      0 0 0755
  set_perm "$MODPATH/uninstall.sh"   0 0 0755
} || {
  chmod -R 0755 "$MODPATH/bin" 2>/dev/null
  chmod 0755 "$MODPATH/service.sh" "$MODPATH/post-fs-data.sh" "$MODPATH/action.sh" "$MODPATH/uninstall.sh" 2>/dev/null
}

ui_print "- 安装完成，重启后开始监管"
