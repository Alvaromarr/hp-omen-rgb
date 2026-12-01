#!/usr/bin/env bash
set -euo pipefail

PACKAGE_NAME="omen-rgb-kbd"
PACKAGE_VERSION="0.1.0"
MODULE_NAME="omen_rgb_kbd"

if [[ ${EUID:-$(id -u)} -ne 0 ]]; then
  echo "Error: run this script as root (for example with sudo)." >&2
  exit 1
fi

modprobe -r "$MODULE_NAME" 2>/dev/null || true
dkms remove -m "$PACKAGE_NAME" -v "$PACKAGE_VERSION" --all >/dev/null 2>&1 || true
rm -rf "/usr/src/${PACKAGE_NAME}-${PACKAGE_VERSION}"
depmod -a

echo "Removed $PACKAGE_NAME $PACKAGE_VERSION."
