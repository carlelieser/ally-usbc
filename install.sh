#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# DESTDIR=/some/folder installs the files there only, for testing.
set -eo pipefail
# In a function so a partial download never runs
main(){
D=${DESTDIR:-}
fail(){ echo "Not installed: $*" >&2; exit 1; }
[ "$(cat /sys/class/dmi/id/board_name)" = RC71L ] || fail "this is only for the 2023 ROG Ally (RC71L)."
if [ -z "$D" ]; then
  [ "$EUID" = 0 ] || fail "run it with sudo."
fi
for c in make gcc insmod curl tar; do command -v $c >/dev/null || fail "$c is missing."; done
# Run from a clone, or fetch the files when piped from curl
src=$(dirname "$(readlink -f "${BASH_SOURCE[0]:-/nonexistent/x}")")
if [ ! -f "$src/module/ally_usbc.c" ]; then
  src=$(mktemp -d); trap 'rm -rf "$src"' EXIT
  curl -fsSL https://github.com/carlelieser/ally-usbc/archive/refs/heads/main.tar.gz | tar -xz --strip-components=1 -C "$src" || fail "download failed."
fi
cd "$src"
install -D -m644 module/ally_usbc.c "$D/etc/ally-usbc/src/ally_usbc.c"
install -D -m644 module/Makefile "$D/etc/ally-usbc/src/Makefile"
[ -e "$D/etc/ally-usbc/docks.conf" ] || install -D -m644 config/docks.conf "$D/etc/ally-usbc/docks.conf"
install -D -m755 ally-usbc "$D/usr/local/bin/ally-usbc"
install -D -m644 -t "$D/etc/systemd/system" systemd/*.service
install -D -m644 -t "$D/etc/udev/rules.d" udev/90-ally-usbc.rules
[ -z "$D" ] || { echo "Files copied to $D"; exit 0; }
if command -v semanage >/dev/null && selinuxenabled 2>/dev/null; then
  semanage fcontext -a -t modules_object_t '/etc/ally-usbc/[^/]+/ally_usbc\.ko' >/dev/null 2>&1 || true
  restorecon -RF /etc/ally-usbc /usr/local/bin/ally-usbc /etc/systemd/system/ally-usbc*.service /etc/udev/rules.d/90-ally-usbc.rules
fi
rm -f "/etc/ally-usbc/$(uname -r)/ally_usbc.ko"
/usr/local/bin/ally-usbc build
systemctl daemon-reload; udevadm control --reload
systemctl enable -q ally-usbc.service ally-usbc-swap.service
/usr/local/bin/ally-usbc register-dock || true
if ! systemctl start ally-usbc.service; then
  [ "$(systemctl show -p ExecMainStatus --value ally-usbc.service)" = 3 ] || fail "the service did not start. See: journalctl -b -u ally-usbc"
  /usr/local/bin/ally-usbc setup-signing
  exit 0
fi
echo "Installed"; echo; /usr/local/bin/ally-usbc status
}
main "$@"
