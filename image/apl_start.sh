#!/bin/sh
#
# apl_start.sh - FreeDJ Boot orchestrator for the CDJ-3000.
#
# This takes the place of the stock player launch. On a rooted CDJ-3000 the
# community deck UPD installs a drop-in that runs this in place of
# /home/root/pdj/EP#### (see freedj-3000 docs/hardware/cdj-3000-install.md).
# It is the CDJ analogue of freesp16's image/launcher.sh, with one difference
# that the hardware forces: the CDJ has no per-insert autoexec hook, so instead
# of being started fresh from a USB mount, this runs *as* the player at boot and
# presents the menu every time the chosen app exits.
#
# What it does, in a loop:
#   1. find the stock player binary and any community apps on a USB stick
#   2. draw the menu (src/cdjmenu.c -> cdjmenu) on /dev/fb0, read the panel
#   3. start the choice; when it exits, show the menu again
#
# Nothing is written to eMMC: community apps are copied to a RAM disk and run
# from there, exactly as freesp16 does. Pull the stick and only the stock row
# remains.
#
# Everything here is config-first so it can be exercised in cdj3k-emu before any
# hardware. Override with the env vars below.

set -u

# ---- config -------------------------------------------------------------------
: "${FREEDJ_DIR:=/home/root/freedj}"            # where cdjmenu + this script live
: "${PDJ_DIR:=/home/root/pdj}"                  # stock player directory
: "${FB_DEV:=/dev/fb0}"
: "${PANEL_DEV:=/dev/subucom_spi1.0}"
: "${RAMDISK:=/tmp/freedj}"                     # apps run from here
: "${MENU_TIMEOUT:=8}"                           # seconds before the default starts (0 = wait)
: "${TITLE:=FreeDJ Boot  CDJ-3000}"
# USB mount points to scan, in order. The first that exists and has files wins.
: "${USB_CANDIDATES:=/run/media/root /media/usb0 /media /mnt/usb}"

LOG="${RAMDISK}/boot.log"
MENU_FILE="${RAMDISK}/menu.txt"
LAST_FILE="${RAMDISK}/last"

log() { echo "$(date 2>/dev/null) $*" >> "$LOG"; }

mkdir -p "$RAMDISK" 2>/dev/null
: > "$LOG"
log "apl_start (FreeDJ Boot) starting; fb=$FB_DEV panel=$PANEL_DEV"

CDJMENU="$FREEDJ_DIR/cdjmenu"
# Self-heal exec bits: packagers (e.g. updpack --add) may drop the +x bit.
chmod +x "$CDJMENU" "$PDJ_DIR"/EP* 2>/dev/null || true
if [ ! -x "$CDJMENU" ]; then
  log "ERROR: $CDJMENU not found/executable; starting stock player and exiting"
  exec_stock() { :; }   # fall through to the stock launch below
fi

# ---- find the stock player ----------------------------------------------------
# Pioneer names it EP<digits>_Main_R-ish; match the first executable EP* in PDJ_DIR.
find_stock() {
  for f in "$PDJ_DIR"/EP*; do
    [ -x "$f" ] && { echo "$f"; return 0; }
  done
  return 1
}
STOCK="$(find_stock)" || STOCK=""
[ -n "$STOCK" ] && log "stock player: $STOCK"

# ---- find the USB stick -------------------------------------------------------
find_usb() {
  # explicit override
  if [ -n "${FREEDJ_USB:-}" ] && [ -d "$FREEDJ_USB" ]; then echo "$FREEDJ_USB"; return 0; fi
  for base in $USB_CANDIDATES; do
    [ -d "$base" ] || continue
    # a candidate is either the mount itself or a dir of mounts (…/root/<label>)
    for d in "$base" "$base"/*/; do
      [ -d "$d" ] || continue
      if ls "$d"/* >/dev/null 2>&1; then echo "${d%/}"; return 0; fi
    done
  done
  return 1
}

# ---- is this an app we can run on the CDJ? ------------------------------------
# aarch64 little-endian ELF. Mirrors freesp16's "recognise by content, not name",
# adapted from armel to aarch64 (ELF class 2, machine 0xB7).
is_cdj_elf() {
  [ -f "$1" ] || return 1
  # bytes: 7f 45 4c 46 | EI_CLASS(2=64) | EI_DATA(1=LE) ; e_machine @0x12 LE = 0x00B7
  magic=$(dd if="$1" bs=1 count=20 2>/dev/null | od -An -tx1 | tr -d ' \n')
  case "$magic" in
    7f454c460201*) ;; *) return 1 ;;        # ELF magic, class=2 (64), data=1 (LE)
  esac
  mach=$(printf '%s' "$magic" | cut -c37-40)  # e_machine, little-endian hex pair
  [ "$mach" = "b700" ]
}

# ---- build the menu file ------------------------------------------------------
# Format consumed by cdjmenu:  id <TAB> label <TAB> tag
build_menu() {
  USB="$(find_usb)" || USB=""
  log "usb: ${USB:-<none>}"
  : > "$MENU_FILE"

  # stock player is always the first row (freesp16: the official software first)
  if [ -n "$STOCK" ]; then
    ver=$(basename "$STOCK")
    printf 'official\tRekordbox (%s)\tSTOCK\n' "$ver" >> "$MENU_FILE"
  fi

  [ -n "$USB" ] || { log "no usb apps"; return 0; }

  # scan <usb>/ and <usb>/apps/ for runnable binaries
  for dir in "$USB" "$USB/apps"; do
    [ -d "$dir" ] || continue
    for f in "$dir"/*; do
      [ -f "$f" ] || continue
      is_cdj_elf "$f" || { log "skip $(basename "$f"): not aarch64 ELF"; continue; }
      id=$(basename "$f"); id=${id%.bin}; id=${id%.app}
      label="$id"
      # optional <id>.ini with name=
      ini="$dir/$id.ini"
      [ -f "$ini" ] && { nm=$(sed -n 's/^name=//p' "$ini" | head -1); [ -n "$nm" ] && label="$nm"; }
      printf '%s\t%s\tLIVE USB\n' "$id|$f" "$label" >> "$MENU_FILE"
      log "app: $id -> $f"
    done
  done
}

# ---- run a community app from RAM --------------------------------------------
run_app() {
  spec="$1"                      # id|path
  id=${spec%%|*}; path=${spec#*|}
  dst="$RAMDISK/run/$id"
  mkdir -p "$RAMDISK/run" 2>/dev/null
  if cp "$path" "$dst" 2>/dev/null; then chmod 0755 "$dst"; else
    log "ERROR copying $path to RAM; running from stick"; dst="$path"
  fi
  log "launch app $id ($dst)"
  # hand it the screen + panel, like the stock player has them
  FREEDJ_STICK="$USB" FREEDJ_APP_ID="$id" \
  OPENDECK_SUBUCOM="$PANEL_DEV" OPENDECK_FBDEV="$FB_DEV" \
    "$dst"
  log "app $id exited ($?)"
}

run_stock() {
  [ -n "$STOCK" ] || { log "no stock player to run"; return 1; }
  log "launch stock $STOCK"
  ( cd "$PDJ_DIR" && "$STOCK" )
  log "stock exited ($?)"
}

# ---- main loop ----------------------------------------------------------------
# If cdjmenu is missing we cannot draw a menu: just run the stock player so the
# deck is never left dark.
if [ ! -x "$CDJMENU" ]; then
  run_stock
  exit 0
fi

while :; do
  build_menu

  # default row: last choice if still present, else row 0
  def=0
  if [ -f "$LAST_FILE" ]; then
    want=$(cat "$LAST_FILE"); i=0
    while IFS= read -r line; do
      field=$(printf '%s' "$line" | cut -f1)
      [ "$field" = "$want" ] && def=$i
      i=$((i+1))
    done < "$MENU_FILE"
  fi

  choice=$("$CDJMENU" --menu "$MENU_FILE" --title "$TITLE" \
                      --fb "$FB_DEV" --panel "$PANEL_DEV" \
                      --default "$def" --timeout "$MENU_TIMEOUT")
  rc=$?
  log "menu -> '$choice' (rc=$rc)"

  case "$choice" in
    OFFICIAL)
      echo official > "$LAST_FILE"
      run_stock ;;
    RUN\ *)
      spec=${choice#RUN }
      echo "$spec" > "$LAST_FILE"
      run_app "$spec" ;;
    RESCAN|*)
      [ "${FREEDJ_ONCE:-0}" = 1 ] && break
      continue ;;        # rescan and redraw
  esac
  [ "${FREEDJ_ONCE:-0}" = 1 ] && break   # test hook: one pass then stop
done
