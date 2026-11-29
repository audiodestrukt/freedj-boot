/*
 * cdjmenu - a framebuffer boot menu for the CDJ-3000 (RK3399), modeled on
 * freesp16's `bootmenu`. It draws a selectable list on /dev/fb0 and reads the
 * sub-CPU panel (/dev/subucom_spi1.0): browse rotary to move, PLAY or the
 * rotary press to start, BACK for the official software, MENU to rescan.
 *
 * It does NOT launch anything itself. Like freesp16, it prints the choice and
 * exits, and the orchestrator (image/apl_start.sh) runs it:
 *     RUN <id>     start this entry
 *     OFFICIAL     start the stock player
 *     RESCAN       look for apps again
 * Exit status mirrors the first word (0 RUN/OFFICIAL, 2 RESCAN, 1 error).
 *
 * Panel frame layout is from freedj-3000 crates/app/src/surface/subucom.rs:
 *   64 bytes, f[2]==0x01 && f[3]==0x04, CRC-16/X-25 over [0..62) little-endian
 *   at offset 62; browse rotary = u16 LE at 14; keys are (byte,mask) bits.
 *
 * Build (device):  aarch64-linux-gnu-gcc -O2 -o cdjmenu src/cdjmenu.c
 * Build (host test): cc -DHOST -O2 -o cdjmenu-host src/cdjmenu.c
 *   host mode renders to a PPM (--ppm) and takes scripted input (--script),
 *   so the layout and selection logic can be checked on a dev box.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#include "font.h"

#define MAX_ENTRIES 64
#define LABEL_MAX   48
#define TAG_MAX     16
#define ID_MAX      96

struct entry {
    char id[ID_MAX];
    char label[LABEL_MAX];
    char tag[TAG_MAX];
    int official;   /* 1 = the stock player row */
};

/* ---- framebuffer abstraction ------------------------------------------- */
struct fb {
    int w, h;
    int bpp;            /* 16 or 32 */
    uint32_t line;      /* bytes per row */
    uint8_t *mem;       /* mapped (device) or malloc'd (host) */
    size_t len;
};

static uint32_t pack(struct fb *fb, uint8_t r, uint8_t g, uint8_t b)
{
    if (fb->bpp == 16)                       /* RGB565 */
        return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    return (0xff << 24) | (r << 16) | (g << 8) | b;  /* XRGB8888 */
}

static void put(struct fb *fb, int x, int y, uint32_t px)
{
    if (x < 0 || y < 0 || x >= fb->w || y >= fb->h) return;
    uint8_t *p = fb->mem + (size_t)y * fb->line + (size_t)x * (fb->bpp / 8);
    if (fb->bpp == 16) { *(uint16_t *)p = (uint16_t)px; }
    else               { *(uint32_t *)p = px; }
}

static void fill(struct fb *fb, int x, int y, int w, int h, uint32_t px)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            put(fb, x + i, y + j, px);
}

static void glyph(struct fb *fb, int x, int y, int scale, char c, uint32_t px)
{
    int idx = (unsigned char)c - FONT_FIRST;
    if (idx < 0 || idx >= FONT_COUNT) idx = '?' - FONT_FIRST;
    for (int row = 0; row < 8; row++) {
        unsigned char bits = FONT[idx][row];
        for (int col = 0; col < 8; col++) {
            if (bits & (0x80 >> col))
                fill(fb, x + col * scale, y + row * scale, scale, scale, px);
        }
    }
}

static void text(struct fb *fb, int x, int y, int scale, const char *s, uint32_t px)
{
    for (; *s; s++) { glyph(fb, x, y, scale, *s, px); x += 8 * scale; }
}

/* ---- panel decode (device build only) ----------------------------------- */
#define PANEL_FRAME 64
#ifndef HOST

static uint16_t crc16_x25(const uint8_t *d, int n)
{
    uint16_t crc = 0xFFFF;
    for (int i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1) ? (crc >> 1) ^ 0x8408 : (crc >> 1);
    }
    return crc ^ 0xFFFF;
}

static int frame_valid(const uint8_t *f)
{
    if (f[2] != 0x01 || f[3] != 0x04) return 0;
    uint16_t want = (uint16_t)(f[62] | (f[63] << 8));
    return crc16_x25(f, 62) == want;
}

static uint16_t u16le(const uint8_t *f, int o) { return (uint16_t)(f[o] | (f[o + 1] << 8)); }

/* key bit tests (byte, mask) from subucom.rs KEYS[] */
#define K_PLAY(f)   ((f)[5]  & 0x01)
#define K_RPRESS(f) ((f)[11] & 0x10)   /* ROTARY_PRESS */
#define K_BACK(f)   ((f)[11] & 0x01)
#define K_MENU(f)   ((f)[10] & 0x20)
#define ROTARY_OFF  14
#endif /* !HOST */

/* ---- drawing the menu --------------------------------------------------- */
struct theme {
    uint32_t bg, header, row, sel, text, dim, accent;
};

static void draw(struct fb *fb, struct entry *e, int n, int cur,
                 const char *title, int countdown)
{
    struct theme t = {
        pack(fb, 16, 18, 24),    /* bg */
        pack(fb, 24, 28, 38),    /* header */
        pack(fb, 28, 32, 44),    /* row */
        pack(fb, 79, 140, 255),  /* sel (accent blue) */
        pack(fb, 235, 238, 245), /* text */
        pack(fb, 140, 148, 165), /* dim */
        pack(fb, 79, 140, 255),  /* accent */
    };

    int scale = fb->h / 240; if (scale < 1) scale = 1; if (scale > 4) scale = 4;
    int pad   = 8 * scale;
    int ch    = 8 * scale;
    int rowh  = ch + pad;
    int top   = rowh + pad;

    fill(fb, 0, 0, fb->w, fb->h, t.bg);
    fill(fb, 0, 0, fb->w, rowh, t.header);
    text(fb, pad, pad / 2, scale, title, t.text);

    int y = top;
    for (int i = 0; i < n; i++, y += rowh) {
        int selected = (i == cur);
        fill(fb, pad / 2, y, fb->w - pad, ch + pad / 2, selected ? t.sel : t.row);
        if (selected)
            fill(fb, pad / 2, y, scale * 2, ch + pad / 2, t.accent);
        uint32_t fg = selected ? pack(fb, 12, 14, 20) : t.text;
        text(fb, pad + scale * 4, y + pad / 4, scale, e[i].label, fg);
        if (e[i].tag[0]) {
            int tx = fb->w - pad - (int)strlen(e[i].tag) * 8 * scale;
            text(fb, tx, y + pad / 4, scale, e[i].tag, selected ? fg : t.dim);
        }
    }

    if (countdown > 0) {
        char line[48];
        snprintf(line, sizeof line, "STARTING IN %d  TURN TO STOP", countdown);
        text(fb, pad, fb->h - ch - pad / 2, scale, line, t.dim);
    }
}

/* ---- entry list --------------------------------------------------------- */
static int load_menu(const char *path, struct entry *e)
{
    FILE *f = path ? fopen(path, "r") : stdin;
    if (!f) { fprintf(stderr, "cdjmenu: cannot open %s\n", path); return -1; }
    char ln[256];
    int n = 0;
    while (n < MAX_ENTRIES && fgets(ln, sizeof ln, f)) {
        char *nl = strchr(ln, '\n'); if (nl) *nl = 0;
        if (!ln[0] || ln[0] == '#') continue;
        /* id \t label \t tag   (tag optional) */
        char *id = ln, *label = strchr(ln, '\t');
        if (!label) continue;
        *label++ = 0;
        char *tag = strchr(label, '\t');
        if (tag) *tag++ = 0;
        memset(&e[n], 0, sizeof e[n]);
        snprintf(e[n].id, ID_MAX, "%s", id);
        snprintf(e[n].label, LABEL_MAX, "%s", label);
        if (tag) snprintf(e[n].tag, TAG_MAX, "%s", tag);
        e[n].official = (strcmp(id, "official") == 0);
        n++;
    }
    if (path) fclose(f);
    return n;
}

static void choose(struct entry *e, int i)
{
    if (e[i].official) { printf("OFFICIAL\n"); fflush(stdout); exit(0); }
    printf("RUN %s\n", e[i].id); fflush(stdout); exit(0);
}

/* ======================================================================== */
#ifdef HOST
/* Host test build: render once to a PPM and apply a scripted input sequence,
 * so layout and selection logic can be checked without a device. */
#include <sys/mman.h>
static int fb_host(struct fb *fb, int w, int h)
{
    fb->w = w; fb->h = h; fb->bpp = 32; fb->line = (uint32_t)w * 4;
    fb->len = (size_t)fb->line * h;
    fb->mem = calloc(1, fb->len);
    return fb->mem ? 0 : -1;
}
static void write_ppm(struct fb *fb, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", fb->w, fb->h);
    for (int y = 0; y < fb->h; y++)
        for (int x = 0; x < fb->w; x++) {
            uint32_t px = *(uint32_t *)(fb->mem + (size_t)y * fb->line + x * 4);
            uint8_t rgb[3] = { (px >> 16) & 0xff, (px >> 8) & 0xff, px & 0xff };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}
#else
/* Device build: real framebuffer + panel. */
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <poll.h>

static int fb_open(struct fb *fb, const char *dev)
{
    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror("open fb"); return -1; }
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) || ioctl(fd, FBIOGET_FSCREENINFO, &fix)) {
        perror("ioctl fb"); close(fd); return -1;
    }
    fb->w = var.xres; fb->h = var.yres; fb->bpp = var.bits_per_pixel;
    fb->line = fix.line_length;
    if (fb->bpp != 16 && fb->bpp != 32) {
        fprintf(stderr, "cdjmenu: unsupported bpp %d\n", fb->bpp); close(fd); return -1;
    }
    fb->len = (size_t)fb->line * fb->h;
    fb->mem = mmap(NULL, fb->len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (fb->mem == MAP_FAILED) { perror("mmap fb"); return -1; }
    return 0;
}
#endif

static void usage(void)
{
    fprintf(stderr,
        "usage: cdjmenu [--menu FILE] [--title STR] [--fb DEV] [--panel DEV]\n"
        "               [--default IDX] [--timeout SEC]\n"
#ifdef HOST
        "   host: [--ppm OUT] [--w N --h N] [--script \"cw cw play\"]\n"
#endif
    );
}

int main(int argc, char **argv)
{
    const char *menu = NULL, *title = "FreeDJ Boot", *fbdev = "/dev/fb0";
    const char *panel = "/dev/subucom_spi1.0";
    int def = 0, timeout = 0;
#ifdef HOST
    const char *ppm = "out.ppm", *script = ""; int W = 1280, H = 720;
#endif
    for (int i = 1; i < argc; i++) {
        if      (!strcmp(argv[i], "--menu")    && i+1 < argc) menu = argv[++i];
        else if (!strcmp(argv[i], "--title")   && i+1 < argc) title = argv[++i];
        else if (!strcmp(argv[i], "--fb")      && i+1 < argc) fbdev = argv[++i];
        else if (!strcmp(argv[i], "--panel")   && i+1 < argc) panel = argv[++i];
        else if (!strcmp(argv[i], "--default") && i+1 < argc) def = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--timeout") && i+1 < argc) timeout = atoi(argv[++i]);
#ifdef HOST
        else if (!strcmp(argv[i], "--ppm")     && i+1 < argc) ppm = argv[++i];
        else if (!strcmp(argv[i], "--w")       && i+1 < argc) W = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--h")       && i+1 < argc) H = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--script")  && i+1 < argc) script = argv[++i];
#endif
        else { usage(); return 1; }
    }
    (void)panel; (void)fbdev;

    struct entry e[MAX_ENTRIES];
    int n = load_menu(menu, e);
    if (n <= 0) { fprintf(stderr, "cdjmenu: no entries\n"); return 1; }
    int cur = (def >= 0 && def < n) ? def : 0;

    struct fb fb = {0};

#ifdef HOST
    if (fb_host(&fb, W, H)) return 1;
    draw(&fb, e, n, cur, title, timeout);
    /* apply scripted tokens, redraw, dump final frame */
    char buf[256]; snprintf(buf, sizeof buf, "%s", script);
    for (char *tok = strtok(buf, " "); tok; tok = strtok(NULL, " ")) {
        if      (!strcmp(tok, "cw"))   cur = (cur + 1) % n;
        else if (!strcmp(tok, "ccw"))  cur = (cur - 1 + n) % n;
        else if (!strcmp(tok, "menu")) { printf("RESCAN\n"); return 2; }
        else if (!strcmp(tok, "back")) { for (int i=0;i<n;i++) if (e[i].official){cur=i;break;} }
        else if (!strcmp(tok, "play")) { draw(&fb,e,n,cur,title,0); write_ppm(&fb,ppm); choose(e,cur); }
    }
    draw(&fb, e, n, cur, title, 0);
    write_ppm(&fb, ppm);
    fprintf(stderr, "cdjmenu(host): rendered %s, selection=%d (%s)\n", ppm, cur, e[cur].id);
    return 0;
#else
    if (fb_open(&fb, fbdev)) return 1;
    int pfd = open(panel, O_RDONLY);
    if (pfd < 0) { perror("open panel"); /* still draw, but no input */ }

    draw(&fb, e, n, cur, title, timeout);

    uint8_t prev[PANEL_FRAME] = {0};
    int have_prev = 0;
    time_t start = time(NULL), last_tick = 0;

    for (;;) {
        int left = timeout > 0 ? timeout - (int)(time(NULL) - start) : -1;
        if (timeout > 0 && left <= 0) choose(e, cur);
        if (timeout > 0 && time(NULL) != last_tick) {
            last_tick = time(NULL);
            draw(&fb, e, n, cur, title, left);
        }
        if (pfd < 0) { struct timespec ts = {0, 50*1000*1000}; nanosleep(&ts, NULL); continue; }

        struct pollfd pf = { .fd = pfd, .events = POLLIN };
        if (poll(&pf, 1, 250) <= 0) continue;

        uint8_t f[PANEL_FRAME];
        ssize_t r = read(pfd, f, PANEL_FRAME);
        if (r != PANEL_FRAME || !frame_valid(f)) continue;

        if (!have_prev) { memcpy(prev, f, PANEL_FRAME); have_prev = 1; continue; }

        int moved = 0;
        int16_t d = (int16_t)(u16le(f, ROTARY_OFF) - u16le(prev, ROTARY_OFF));
        if (d) { timeout = 0; /* any input cancels the countdown */
                 cur += (d > 0) ? 1 : -1;
                 if (cur < 0) cur = 0; if (cur >= n) cur = n - 1;
                 moved = 1; }

        /* rising edges */
        #define EDGE(cur,prv,test) ((test(cur)) && !(test(prv)))
        if (EDGE(f, prev, K_PLAY) || EDGE(f, prev, K_RPRESS)) choose(e, cur);
        if (EDGE(f, prev, K_MENU)) { printf("RESCAN\n"); fflush(stdout); return 2; }
        if (EDGE(f, prev, K_BACK)) {
            int off = -1; for (int i = 0; i < n; i++) if (e[i].official) off = i;
            if (off >= 0) {
                if (cur == off) choose(e, off);   /* BACK twice: start official */
                cur = off; moved = 1; timeout = 0;
            }
        }
        #undef EDGE

        if (moved) draw(&fb, e, n, cur, title, 0);
        memcpy(prev, f, PANEL_FRAME);
    }
#endif
}
