#!/system/bin/sh
MODDIR=${0%/*}
PKG="li.lyc.dhcpv6"
WORK_DIR="/data/user_de/0/$PKG/no_backup"

if [ -f "$WORK_DIR/dhcpv6d.pid" ]; then
  PID=$(cat "$WORK_DIR/dhcpv6d.pid" 2>/dev/null)
  [ -n "$PID" ] && kill -TERM "$PID" 2>/dev/null
  sleep 1
fi

if [ -x "$MODDIR/bin/libdhcpv6d.so" ]; then
  "$MODDIR/bin/libdhcpv6d.so" --cleanup --work-dir "$WORK_DIR" 2>/dev/null
  "$MODDIR/bin/libdhcpv6d.so" --cleanup --work-dir "/data/adb/kanodhcpv6/runtime" 2>/dev/null
fi

rm -rf /data/adb/kanodhcpv6
