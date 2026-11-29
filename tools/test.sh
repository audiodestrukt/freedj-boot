#!/bin/sh
# FreeDJ Boot self-tests: the menu renderer (host build) and the orchestrator
# shell logic. No device needed. Run: make test  (or tools/test.sh)
set -eu
cd "$(dirname "$0")/.."

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

echo "== build host menu =="
cc -DHOST -O2 -Wall -o "$OUT/cdjmenu-host" src/cdjmenu.c

echo "== render + selection logic =="
cat > "$OUT/menu.txt" <<EOF
official	Rekordbox (CDJ-3000)	STOCK
opendeck	OpenDeck	LIVE USB
doom	DOOM	LIVE USB
EOF
# cw cw should land on index 2 (doom)
sel=$("$OUT/cdjmenu-host" --menu "$OUT/menu.txt" --ppm "$OUT/a.ppm" --script "cw cw" 2>&1 | sed -n 's/.*selection=\([0-9]*\).*/\1/p')
[ "$sel" = 2 ] || fail "expected selection 2, got '$sel'"
[ -s "$OUT/a.ppm" ] || fail "no PPM rendered"
# play on official (back then play) should print OFFICIAL
out=$("$OUT/cdjmenu-host" --menu "$OUT/menu.txt" --ppm "$OUT/b.ppm" --script "cw back play" || true)
echo "$out" | grep -q '^OFFICIAL$' || fail "back+play did not choose OFFICIAL (got: $out)"
# play on a community row prints RUN <id>
out=$("$OUT/cdjmenu-host" --menu "$OUT/menu.txt" --ppm "$OUT/c.ppm" --script "cw play" || true)
echo "$out" | grep -q '^RUN opendeck$' || fail "cw+play did not RUN opendeck (got: $out)"
echo "   ok"

echo "== orchestrator: build_menu / is_cdj_elf / RAM copy =="
root="$OUT/sys"; mkdir -p "$root/freedj" "$root/pdj" "$root/usb/apps"
printf '#!/bin/sh\nexit 0\n' > "$root/pdj/EP1234_Main_R"; chmod +x "$root/pdj/EP1234_Main_R"
# valid aarch64 ELF header
python3 - "$root/usb/opendeck" <<'PY'
import sys,struct
h=bytearray(64); h[0:4]=b'\x7fELF'; h[4]=2; h[5]=1; h[6]=1
struct.pack_into('<H',h,0x12,0xB7); open(sys.argv[1],'wb').write(h+b'\0'*32)
PY
chmod +x "$root/usb/opendeck"; printf 'name=OpenDeck\n' > "$root/usb/opendeck.ini"
# x86 ELF must be rejected
python3 - "$root/usb/apps/wrongarch" <<'PY'
import sys,struct
h=bytearray(64); h[0:4]=b'\x7fELF'; h[4]=2; h[5]=1; h[6]=1
struct.pack_into('<H',h,0x12,0x3E); open(sys.argv[1],'wb').write(h+b'\0'*32)
PY
chmod +x "$root/usb/apps/wrongarch"
echo text > "$root/usb/readme.txt"
# stub cdjmenu picks the opendeck row
cat > "$root/freedj/cdjmenu" <<'STUB'
#!/bin/sh
mf=""; while [ $# -gt 0 ]; do [ "$1" = "--menu" ] && mf="$2"; shift; done
echo "RUN $(grep opendeck "$mf" | head -1 | cut -f1)"
STUB
chmod +x "$root/freedj/cdjmenu"

FREEDJ_ONCE=1 FREEDJ_DIR="$root/freedj" PDJ_DIR="$root/pdj" RAMDISK="$root/ram" \
  FREEDJ_USB="$root/usb" USB_CANDIDATES="$root/usb" sh image/apl_start.sh || true

grep -q '^official	' "$root/ram/menu.txt"            || fail "no official row"
grep -q 'OpenDeck	LIVE USB' "$root/ram/menu.txt"     || fail "opendeck not listed with .ini name"
grep -q 'wrongarch' "$root/ram/menu.txt"              && fail "x86 binary should be rejected"
[ -x "$root/ram/run/opendeck" ]                        || fail "app not copied to RAM"
echo "   ok"

echo "ALL TESTS PASSED"
