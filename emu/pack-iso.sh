#!/usr/bin/env bash
# Build a cdj3k-emu image (plaintext .iso, no key) that boots into FreeDJ Boot.
#
# It takes freedj-3000's emulator rootfs and injects our launcher, menu binary,
# the stock-row shim and the systemd drop-in with updpack.py's --add, so the
# emulator boots to the menu instead of straight into OpenDeck. OpenDeck is
# still there: it is the menu's "stock" row.
#
# Prereqs:
#   - Docker Desktop running (arm64 emulation)
#   - a checkout of freedj-3000 (has tools/upd/updpack.py and deploy/cdj3000/emu)
#   - out/cdjmenu built for aarch64  (run emu/build-aarch64.sh first)
#
# Usage:
#   FREEDJ3000=/path/to/freedj-3000 ./emu/pack-iso.sh [--version 0.0.0-freedjboot]
set -euo pipefail
cd "$(dirname "$0")/.."

FREEDJ3000=${FREEDJ3000:?set FREEDJ3000=/path/to/freedj-3000}
VERSION=0.0.0-freedjboot
[ "${1:-}" = "--version" ] && VERSION=$2

[ -x out/cdjmenu ] || { echo "out/cdjmenu missing - run emu/build-aarch64.sh first" >&2; exit 1; }

ROOTFS=out/emu-rootfs.tar
if [ ! -s "$ROOTFS" ]; then
  echo "== building emu rootfs (freedj-3000) =="
  ( cd "$FREEDJ3000" && deploy/cdj3000/emu/build-rootfs.sh "$OLDPWD/$ROOTFS" )
fi

# OpenDeck binary to bundle as the "stock" app. Prefer a prebuilt one in
# freedj-3000; otherwise the emulator image will have only the menu + fbdemo.
OPENDECK_ADD=()
od=$(ls "$FREEDJ3000"/target/aarch64-unknown-linux-gnu/release/opendeck* 2>/dev/null | head -1 || true)
if [ -n "$od" ]; then OPENDECK_ADD=(--add "$od:opt/opendeck/opendeck"); fi

echo "== packing emulator ISO with FreeDJ Boot =="
python3 "$FREEDJ3000/tools/upd/updpack.py" emu \
  --rootfs "$ROOTFS" \
  "${OPENDECK_ADD[@]}" \
  --add out/cdjmenu:home/root/freedj/cdjmenu \
  --add image/apl_start.sh:home/root/freedj/apl_start.sh \
  --add emu/overlay/home/root/freedj/freedj.env:home/root/freedj/freedj.env \
  --add emu/overlay/home/root/pdj/EP_opendeck:home/root/pdj/EP_opendeck \
  --add emu/overlay/etc/systemd/system/opendeck.service.d/freedj.conf:etc/systemd/system/opendeck.service.d/freedj.conf \
  --version "$VERSION" --out out

echo
echo "Done. Plaintext image: out/CDJ3Kv*-OPENDECK-EMU.iso"
echo "Next:"
echo "  1) put out/fbdemo on the emulator's USB stick (rename to e.g. 'fbdemo')"
echo "  2) cdj3k-emu --instance 1 --model cdj3k --provision out/CDJ3Kv*-OPENDECK-EMU.iso"
echo "     (see emu/README.md)"
