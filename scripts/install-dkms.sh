#!/usr/bin/env bash
set -euo pipefail

PACKAGE_NAME="omen-rgb-kbd"
PACKAGE_VERSION="0.1.0"
MODULE_NAME="omen_rgb_kbd"

if [[ ${EUID:-$(id -u)} -ne 0 ]]; then
  echo "Error: run this script as root (for example with sudo)." >&2
  exit 1
fi

if ! command -v dkms >/dev/null 2>&1; then
  echo "Error: dkms is not installed." >&2
  exit 1
fi

modprobe -r "$MODULE_NAME" 2>/dev/null || true

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd -- "$SCRIPT_DIR/.." && pwd)"
SOURCE_DIR="/usr/src/${PACKAGE_NAME}-${PACKAGE_VERSION}"

install -d "$SOURCE_DIR"
install -m 0644 \
  "$REPO_DIR/omen_rgb_kbd.c" \
  "$REPO_DIR/Makefile" \
  "$REPO_DIR/dkms.conf" \
  "$SOURCE_DIR/"

dkms remove -m "$PACKAGE_NAME" -v "$PACKAGE_VERSION" --all >/dev/null 2>&1 || true
dkms add "$SOURCE_DIR"
dkms build -m "$PACKAGE_NAME" -v "$PACKAGE_VERSION"
dkms install -m "$PACKAGE_NAME" -v "$PACKAGE_VERSION" --force

depmod -a
modprobe "$MODULE_NAME"

echo "Installed $PACKAGE_NAME $PACKAGE_VERSION and loaded $MODULE_NAME."
