#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
[ "$EUID" = 0 ] || { echo "Run it with sudo."; exit 1; }
# Units are disabled, not stopped: the USB-C driver should stay on until shutdown.
systemctl disable ally-usbc.service ally-usbc-swap.service
rm -f /etc/systemd/system/ally-usbc.service /etc/systemd/system/ally-usbc-swap.service /etc/udev/rules.d/90-ally-usbc.rules /usr/local/bin/ally-usbc
rm -rf /etc/ally-usbc
command -v semanage >/dev/null && semanage fcontext -d '/etc/ally-usbc/[^/]+/ally_usbc\.ko' 2>/dev/null
systemctl daemon-reload; udevadm control --reload
echo "Removed. Reboot for changes to take effect."
