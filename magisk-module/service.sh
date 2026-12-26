#!/system/bin/sh
MODDIR=${0%/*}
PKG="li.lyc.dhcpv6"

# Wait cleanly for Android boot completion
while [ "$(getprop sys.boot_completed)" != "1" ]; do
  sleep 3
done
sleep 2

# Auto-install manager APK on first boot if customize.sh ran before PackageManager was ready
if ! pm path "$PKG" >/dev/null 2>&1 && [ -f "$MODDIR/apk/KanoDHCPv6.apk" ]; then
  pm install -r "$MODDIR/apk/KanoDHCPv6.apk" >/dev/null 2>&1 || true
fi

APP_UID=$(stat -c '%u' "/data/user_de/0/$PKG" 2>/dev/null || stat -c '%u' "/data/data/$PKG" 2>/dev/null || echo 0)
WORK_DIR="/data/user_de/0/$PKG/no_backup"
if [ ! -d "/data/user_de/0/$PKG" ]; then
  WORK_DIR="/data/adb/kanodhcpv6/runtime"
  mkdir -p "$WORK_DIR"
fi

# Respect user switch if policy file exists and explicitly disabled
if [ -f "$WORK_DIR/daemon_policy.json" ] && grep -q '"enabled":false' "$WORK_DIR/daemon_policy.json"; then
  exit 0
fi

BIN="$MODDIR/bin/libdhcpv6d.so"
if [ -x "$BIN" ]; then
  "$BIN" --daemon \
    --work-dir "$WORK_DIR" \
    --app-uid "$APP_UID" \
    --watch-dir "/data/user_de/0/$PKG" \
    --watch-dir "/data/data/$PKG"
fi
