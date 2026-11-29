# Testing FreeDJ Boot in cdj3k-emu

Yes — the whole menu + launcher can be tested in the emulator, with **no LUKS
key and no hardware**. cdj3k-emu boots freedj-3000's OpenDeck rootfs (Debian
arm64 + systemd) and provides the two devices the menu needs for real:
`/dev/fb0` (the 1280×720 screen) and `/dev/subucom_spi1.0` (the sub-CPU panel —
the emulator's drawn rotary / PLAY / BACK / MENU feed it actual frames).

We splice the menu in front of OpenDeck with a systemd **drop-in** that points
the existing `opendeck.service` at our launcher (keeping all its device
ordering). OpenDeck doesn't go away — it becomes the menu's **stock row**.

```
boot ─▶ opendeck.service (drop-in) ─▶ apl_start.sh ─▶ cdjmenu  ┌─ "Rekordbox (stock)" ─▶ /home/root/pdj/EP_opendeck ─▶ OpenDeck
                                                    (the menu) ├─ "fbdemo (LIVE USB)"  ─▶ /media/usb/fbdemo
                                                               └─ … any aarch64 app on the stick
   (quit an app ─▶ back to the menu)
```

## Prerequisites

- **Docker Desktop running** (arm64 emulation — same assumption as
  freedj-3000's `build-rootfs.sh`). Your Mac has no aarch64 cross-gcc, so we
  compile inside an arm64 container.
- A checkout of **freedj-3000** (for `tools/upd/updpack.py` and the emu rootfs)
  and of **cdj3k-emu** to run the image.

## Steps

```sh
cd freedj-boot

# 1. Cross-compile the menu + the demo app for aarch64 (arm64 container).
./emu/build-aarch64.sh
#   -> out/cdjmenu   (the menu, aarch64 ELF)
#   -> out/fbdemo    (a tiny community app: fills the screen, quits on a press)

# 2. Build a plaintext emulator ISO that boots into the menu.
FREEDJ3000=/path/to/freedj-3000 ./emu/pack-iso.sh
#   -> out/CDJ3Kv*-OPENDECK-EMU.iso   (no key needed for the plaintext .iso)

# 3. Put the demo app on the emulator's USB stick.
#    cdj3k-emu mounts a stick at /media/usb; point it at a folder/image holding:
#        fbdemo            (out/fbdemo, renamed - the file name is the label)
#        fbdemo.ini        optional:  name=FB Demo
cp out/fbdemo /path/to/emu-stick/fbdemo
printf 'name=FB Demo\n' > /path/to/emu-stick/fbdemo.ini

# 4. Boot it in cdj3k-emu (provision the plaintext ISO into a slot).
cdj3k-emu --instance 1 --model cdj3k --provision out/CDJ3Kv*-OPENDECK-EMU.iso
```

## What you should see

1. The deck boots to the **FreeDJ Boot** menu on the 1280×720 screen: a header,
   the stock row first (`Rekordbox (EP_opendeck) · STOCK`), then `FB Demo ·
   LIVE USB` from the stick.
2. **Turn the browse rotary** → the highlight moves. **Push the rotary or PLAY**
   → that entry starts.
3. Pick **FB Demo** → a teal screen (the community app has the framebuffer +
   panel). Press **PLAY / rotary** → it exits and **the menu returns** — the
   core freesp16 loop, proven.
4. Pick **Rekordbox (stock)** → OpenDeck starts, exactly as the emulator runs it
   today.

Everything the menu does runs from RAM; nothing is written to the slot's eMMC.

## Watching it / debugging

The emulator exposes a serial console. The launcher logs to `/tmp/freedj/boot.log`
inside the guest (menu choices, which apps were found, which were skipped and
why). `RUST_LOG`/OpenDeck logs go to the same console as today.

A one-shot, non-interactive sanity check (build only, no emulator) already runs
on your Mac:

```sh
make test     # host render + the orchestrator's scan/elf-filter/RAM-copy logic
```

## If something's off

- **Menu doesn't appear, OpenDeck starts straight away** → the drop-in didn't
  land. Check `systemctl cat opendeck.service` in the guest shows our
  `ExecStart=/bin/sh /home/root/freedj/apl_start.sh`.
- **`FB Demo` not listed** → the stick isn't at a path in `USB_CANDIDATES`
  (`/media/usb …` in `freedj.env`), or `fbdemo` isn't an aarch64 ELF
  (`boot.log` says which files were skipped and why).
- **Panel doesn't move the selection** → confirm the rotary byte offset against
  the emulator's `docs/subucom.md`; the menu uses offset 14 (from
  freedj-3000's `subucom.rs`). This is exactly the kind of thing the emulator
  is for — fix it here before trusting it on a deck.
