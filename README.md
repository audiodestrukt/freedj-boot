# FreeDJ Boot

A community boot menu for the Pioneer / AlphaTheta **CDJ-3000**, in the spirit of
[freesp16](https://github.com/freesp16/bootmenu) (TORAIZ SP-16) and the M-VAVE
FM-1 `fm1-dock`: plug in a USB stick, pick what the deck runs — the stock
Rekordbox player, or community software from the stick.

This is a **working prototype of the menu + launcher**, testable today on a dev
box and in [cdj3k-emu](https://github.com/nsaintot/cdj3k-emu). It is **not** a
finished install for a real deck, because of one hardware fact explained below.

> Independent community project. Not affiliated with or endorsed by AlphaTheta /
> Pioneer DJ. CDJ-3000 and Rekordbox are their trademarks, used here only to say
> which hardware this targets. No firmware is included.

## Why the CDJ needs a different approach than freesp16

freesp16 works because the SP-16 firmware **ships with a per-insert hook**: udev
runs `/root/pdj/decrypt_autoexec.sh` on every FAT stick, which AES-decrypts
`autoexec.bin`, loop-mounts it, and runs `./autoexec.sh` **as root**. Nothing is
installed; pull the stick and the stock app returns. The only gate is the
per-unit AES key.

The **CDJ-3000 has no such hook.** Its one USB code path is the firmware
updater: it looks for `CDJ3Kv###.UPD`, decrypts a **LUKS1** container
(aes-xts-plain64, 512-bit), mounts the inner ISO, and runs its scripts — which
**write to eMMC**. (See `reversing/cdj-3000/PLAN.md` and
`freedj-3000/tools/upd/updpack.py`.)

So a CDJ boot menu is necessarily **two stages**:

| Stage | What | Status |
|---|---|---|
| **1. Persistent root** | A custom `.UPD` that installs a drop-in to run our launcher in place of the stock player. This is the [`emmaworley/cdj3k-root`](https://github.com/emmaworley/cdj3k-root) / `freedj-3000` deck-UPD mechanism. | **Blocked on the 64-byte LUKS packaging key** (hardware extraction: UART console / `dmsetup table --showkeys` during an update / eMMC dump). |
| **2. The menu itself** | Re-create freesp16's experience in software we install once: scan USB, draw a selector, launch stock-vs-community, return on exit. | **This repo.** Buildable and testable now. |

Stage 2 doesn't need the key — it runs in the emulator against the plaintext
ISO, and that's where to build and debug it before any hardware.

## What's here

```
src/cdjmenu.c     framebuffer menu renderer + sub-CPU panel input (the "bootmenu" binary)
src/font.h        generated 8x8 font (tools/make-font.py)
image/apl_start.sh  the orchestrator: scans USB, runs cdjmenu, launches the choice, loops
tools/make-font.py  regenerate the font
tools/test.sh       host self-tests (render + logic), no device needed
Makefile
```

### The menu (`cdjmenu`)

A small C program modeled on freesp16's `bootmenu`. It draws a selectable list on
`/dev/fb0` and reads the CDJ-3000 sub-CPU panel at `/dev/subucom_spi1.0`. The
panel frame layout is taken from freedj-3000's `crates/app/src/surface/subucom.rs`:

- 64-byte frames, validated by `f[2]==0x01 && f[3]==0x04` + CRC-16/X-25 over
  bytes `[0..62)` little-endian at offset 62;
- **browse rotary** = `u16` LE at offset 14 → move the selection;
- **PLAY** (byte 5 / 0x01) or **rotary press** (byte 11 / 0x10) → start;
- **BACK** (byte 11 / 0x01) → jump to the stock row (again → start it);
- **MENU** (byte 10 / 0x20) → rescan.

Like freesp16 it **launches nothing itself** — it prints the choice (`RUN <id>`,
`OFFICIAL`, `RESCAN`) and exits, and the orchestrator acts on it.

### The orchestrator (`apl_start.sh`)

The CDJ counterpart of freesp16's `launcher.sh`. Installed (Stage 1) to run in
place of `/home/root/pdj/EP####`, it loops:

1. find the stock player (`EP*` in `/home/root/pdj`) and community apps on USB
   (recognised **by content** — aarch64 LE ELF, `e_machine 0xB7` — not by name,
   so an x86 or armel binary is skipped);
2. build the menu (stock row first, then each app, with its `name=` from an
   optional `<id>.ini`);
3. run `cdjmenu`;
4. `OFFICIAL` → run the stock player; `RUN id` → copy the app to a **RAM disk**
   and run it with the screen + panel to itself; on exit, back to the menu.

Nothing touches eMMC — apps run from RAM, so pulling the stick leaves only the
stock row. Every path is overridable by env var (see the top of the script) so
it can run in the emulator.

## Build & test (no hardware)

```sh
make test          # builds the host menu and runs render + orchestrator tests
make host          # out/cdjmenu-host : renders to a PPM, takes scripted input
make device        # out/cdjmenu : aarch64 build (needs aarch64-linux-gnu-gcc)
make font          # regenerate src/font.h
```

Preview the menu as an image:

```sh
printf 'official\tRekordbox (CDJ-3000)\tSTOCK\nopendeck\tOpenDeck\tLIVE USB\n' > menu.txt
out/cdjmenu-host --menu menu.txt --title "FreeDJ Boot  CDJ-3000" --ppm menu.ppm --script "cw"
# menu.ppm -> PNG with any viewer / `sips -s format png menu.ppm --out menu.png`
```

## Trying it in cdj3k-emu

The emulator provides `/dev/fb0` (fbdev) and `/dev/subucom_spi1.0` (the drawn
panel), so both the renderer and the panel input are exercised for real. There's
a turnkey harness under [`emu/`](emu/README.md):

```sh
./emu/build-aarch64.sh                         # cross-compile in an arm64 container
FREEDJ3000=/path/to/freedj-3000 ./emu/pack-iso.sh   # plaintext ISO, no key
# put out/fbdemo on the emulator stick, then:
cdj3k-emu --instance 1 --model cdj3k --provision out/CDJ3Kv*-OPENDECK-EMU.iso
```

It splices a systemd drop-in so the existing `opendeck.service` runs the menu;
OpenDeck becomes the menu's "stock" row, and `out/fbdemo` is a community app on
the stick that proves the launch→quit→menu loop. Full steps, what you should
see, and debugging are in [`emu/README.md`](emu/README.md). Requires Docker
Desktop running (arm64).

## Status & caveats

- **Stage 1 (the key) is the real blocker.** Without the LUKS packaging key you
  cannot build a `.UPD` a real deck will accept, so this can't be installed on
  hardware yet. Everything in this repo is Stage 2 and runs without it.
- The panel offsets are from the emulator's published layout; **confirm the
  rotary/PLAY/BACK bytes on a real deck** before trusting them there.
- Community apps must be **aarch64 / glibc 2.17** (unlike the SP-16's armel /
  glibc 2.13 — a freesp16 app binary will not run here).
- The **XDJ-1000** is a different, older generation (likely not the same LUKS
  `.UPD` scheme). Classify its update format before assuming this approach ports.

## License

GPL-3.0-or-later.
