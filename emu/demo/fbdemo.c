/*
 * fbdemo - a minimal "community app" for testing FreeDJ Boot in cdj3k-emu.
 *
 * It fills /dev/fb0 with a colour and waits for a panel press (PLAY or the
 * rotary press), then exits. That is all it needs to do: it proves the boot
 * menu can launch a community binary, hand it the screen + panel, and get the
 * menu back when it quits.
 *
 * aarch64 build (see emu/build-aarch64.sh):
 *   aarch64-linux-gnu-gcc -O2 -o fbdemo emu/demo/fbdemo.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

#define FRAME 64
static uint16_t crc16_x25(const uint8_t *d, int n) {
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; i++) { c ^= d[i];
        for (int b = 0; b < 8; b++) c = (c & 1) ? (c >> 1) ^ 0x8408 : (c >> 1); }
    return c ^ 0xFFFF;
}

int main(int argc, char **argv)
{
    const char *fbdev = "/dev/fb0", *panel = "/dev/subucom_spi1.0";
    const char *env;
    if ((env = getenv("OPENDECK_FBDEV")))   fbdev = env;
    if ((env = getenv("OPENDECK_SUBUCOM"))) panel = env;

    int fd = open(fbdev, O_RDWR);
    if (fd < 0) { perror("open fb"); return 1; }
    struct fb_var_screeninfo var; struct fb_fix_screeninfo fix;
    ioctl(fd, FBIOGET_VSCREENINFO, &var); ioctl(fd, FBIOGET_FSCREENINFO, &fix);
    size_t len = (size_t)fix.line_length * var.yres;
    uint8_t *mem = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) { perror("mmap"); return 1; }

    /* teal fill; a diagonal so it's obviously a different program than the menu */
    for (unsigned y = 0; y < var.yres; y++)
        for (unsigned x = 0; x < var.xres; x++) {
            uint8_t r = 20, g = 160 - (x * 80 / var.xres), b = 160;
            uint8_t *p = mem + (size_t)y * fix.line_length + x * (var.bits_per_pixel / 8);
            if (var.bits_per_pixel == 16) *(uint16_t*)p = ((r>>3)<<11)|((g>>2)<<5)|(b>>3);
            else *(uint32_t*)p = (0xff<<24)|(r<<16)|(g<<8)|b;
        }
    fprintf(stderr, "fbdemo: running (%ux%u %ubpp). Press PLAY or the rotary to quit.\n",
            var.xres, var.yres, var.bits_per_pixel);

    int pfd = open(panel, O_RDONLY);
    if (pfd < 0) { sleep(5); return 0; }  /* no panel: just show for 5s */
    for (;;) {
        struct pollfd pf = { .fd = pfd, .events = POLLIN };
        if (poll(&pf, 1, 1000) <= 0) continue;
        uint8_t f[FRAME];
        if (read(pfd, f, FRAME) != FRAME) continue;
        if (f[2] != 0x01 || f[3] != 0x04) continue;
        if (crc16_x25(f, 62) != (uint16_t)(f[62] | (f[63] << 8))) continue;
        if ((f[5] & 0x01) || (f[11] & 0x10)) break;  /* PLAY or ROTARY_PRESS */
    }
    fprintf(stderr, "fbdemo: quitting, menu should return.\n");
    (void)argc; (void)argv;
    return 0;
}
