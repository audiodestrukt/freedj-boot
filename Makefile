# FreeDJ Boot - a community boot menu for the CDJ-3000.
#
#   make font      regenerate src/font.h from tools/make-font.py
#   make host      build cdjmenu-host (renders to PPM, scripted input) for dev boxes
#   make device    cross-compile cdjmenu for the deck (aarch64)
#   make test      build host + run the shell/logic self-tests
#   make clean

CROSS  ?= aarch64-linux-gnu-
CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra

SRC := src/cdjmenu.c
HDR := src/font.h

.PHONY: all host device font test clean
all: host

$(HDR): tools/make-font.py
	python3 tools/make-font.py

font: $(HDR)

host: out/cdjmenu-host
out/cdjmenu-host: $(SRC) $(HDR)
	@mkdir -p out
	$(CC) -DHOST $(CFLAGS) -o $@ $(SRC)

device: out/cdjmenu
out/cdjmenu: $(SRC) $(HDR)
	@mkdir -p out
	$(CROSS)gcc $(CFLAGS) -o $@ $(SRC)

test: host
	tools/test.sh

clean:
	rm -rf out
