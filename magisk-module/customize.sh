#!/system/bin/sh
SKIPUNZIP=0

MODVER=$(grep '^version=' "$MODPATH/module.prop" 2>/dev/null | cut -d= -f2)
MODVER=${MODVER:-v2.1.0}

ui_print "*********************************************"
ui_print "  KanoDHCPv6-Client-Android $MODVER"
ui_print "*********************************************"

ARCH_ABI=$(getprop ro.product.cpu.abi)
case "$ARCH_ABI" in
  arm64*) ABI_DIR="arm64-v8a" ;;
  armeabi*) ABI_DIR="armeabi-v7a" ;;
  x86_64*) ABI_DIR="x86_64" ;;
  *) ABI_DIR="arm64-v8a" ;;
esac

mkdir -p "$MODPATH/bin"
if [ -f "$MODPATH/apk/KanoDHCPv6.apk" ]; then
  ui_print "- 正在提取原生引擎 ($ABI_DIR)..."
  unzip -p "$MODPATH/apk/KanoDHCPv6.apk" "lib/$ABI_DIR/libdhcpv6d.so" > "$MODPATH/bin/libdhcpv6d.so"
  chmod 0755 "$MODPATH/bin/libdhcpv6d.so"

  ui_print "- 正在安装/更新 KanoDHCPv6 管理器..."
  pm install -r "$MODPATH/apk/KanoDHCPv6.apk" >/dev/null 2>&1 || \
    ui_print "! 提示: 系统启动后可手动安装模块内 apk/KanoDHCPv6.apk"
fi

set_perm_recursive "$MODPATH" 0 0 0755 0644
[ -f "$MODPATH/bin/libdhcpv6d.so" ] && set_perm "$MODPATH/bin/libdhcpv6d.so" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
set_perm "$MODPATH/uninstall.sh" 0 0 0755
ui_print "- 安装完成"
