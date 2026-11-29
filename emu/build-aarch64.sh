#!/usr/bin/env bash
# Cross-compile the FreeDJ Boot binaries for the CDJ-3000 / cdj3k-emu (aarch64).
#
# Your Mac has no aarch64 cross-gcc, so this builds inside an arm64 Debian
# container with gcc - the same toolchain assumption as freedj-3000's
# deploy/cdj3000/emu/build-rootfs.sh (Docker/arm64; needs qemu binfmt on an
# x86 host, which Docker Desktop provides).
#
#   Docker Desktop must be running.
#   ./emu/build-aarch64.sh            -> out/cdjmenu, out/fbdemo (aarch64 ELF)
set -euo pipefail
cd "$(dirname "$0")/.."
eng=${CONTAINER_ENGINE:-$(command -v podman || command -v docker)}
mkdir -p out

"$eng" run --rm --platform linux/arm64 \
  -v "$PWD":/src -w /src docker.io/library/debian:bookworm-slim \
  sh -euc '
    apt-get update >/dev/null
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends gcc libc6-dev >/dev/null
    gcc -O2 -Wall -Wextra -o out/cdjmenu src/cdjmenu.c
    gcc -O2 -Wall -Wextra -o out/fbdemo  emu/demo/fbdemo.c
    echo "built:"; file out/cdjmenu out/fbdemo 2>/dev/null || ls -l out/cdjmenu out/fbdemo
  '
echo "aarch64 binaries in out/ (cdjmenu, fbdemo)"
