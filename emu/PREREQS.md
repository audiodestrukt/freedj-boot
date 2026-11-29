# Emulator run: prerequisites

What the `emu/` scripts need, and how they fail if it's missing. Both scripts
run a **preflight** and stop early with a `MISSING:` line rather than failing
deep in a build.

## Host tools

| Need | For | Install |
|---|---|---|
| **Docker (or podman), running** | cross-compiling for aarch64 (`build-aarch64.sh`) and building the emu rootfs | Docker Desktop; start it with `open -a Docker` |
| **linux/arm64 execution** | the arm64 build container | native on Apple Silicon; on an **x86** host: `apt install qemu-user-static` (binfmt). Docker Desktop usually provides it. |
| **genisoimage** or **mkisofs** | `updpack.py emu` builds the ISO on the host | `apt install genisoimage` / `brew install cdrtools` |
| **python3** | runs `updpack.py` | preinstalled on most systems |

## Checkouts

| Need | For |
|---|---|
| **freedj-3000** checkout, path in `$FREEDJ3000` | `tools/upd/updpack.py` + `deploy/cdj3000/emu` (the rootfs) |
| **cdj3k-emu** | actually booting the image (`cdj3k-emu --provision`) |

## Optional

- A prebuilt **OpenDeck aarch64** binary at
  `freedj-3000/target/aarch64-unknown-linux-gnu/release/opendeck*`. If present,
  `pack-iso.sh` bundles it and the menu's **stock row** launches OpenDeck.
  Without it, the menu and the `fbdemo` community app still work; the stock row
  just has nothing to start.

## Quick check

```sh
./emu/build-aarch64.sh        # stops with MISSING: ... if Docker/arm64 absent
FREEDJ3000=/path/to/freedj-3000 ./emu/pack-iso.sh   # stops with MISSING: ... if a host tool/checkout is absent
```

On an **x86 i9** specifically: the one easy-to-miss item is arm64 binfmt — if
`build-aarch64.sh` reports missing arm64 emulation, run
`docker run --privileged --rm tonistiigi/binfmt --install arm64` (or
`apt install qemu-user-static`) once, then retry.
