// doomgeneric platform layer: My Arcade Micro Player Max (HiChip HC16xx, 240x320 fb0).
// Set DOOM_FAKE=<dir> to use plain files instead of the devices (for testing under qemu).
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/cachectl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomtype.h"
#include "i_system.h"
#include "m_argv.h"

#define SRC_W 320
#define SRC_H 200
#define OUT_W 240
#define OUT_H 180   // 4:3, the shape Doom was drawn for
#define FB_W 240
#define FB_H 320

extern int key_nextweapon, joybspeed;
extern boolean menuactive, messageNeedsInput;
extern int messageToPrint;

static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;
static int fb = -1, pages = 1, back;
static uint8_t *fbmem;
static const volatile uint8_t *mcu;
static uint8_t cur[14], prev[14];
static const char *fake;

static void on_term(int sig) { (void)sig; _exit(0); }

static void die(const char *what)
{
    printf("namco: %s: %s\n", what, strerror(errno));
    fflush(stdout);
    _exit(1);
}

static void flush_page(uint8_t *p, size_t n) { if (!fake) cacheflush(p, n, DCACHE); }

static void clear_screen(void)
{
    memset(fbmem, 0, fix.line_length * FB_H * pages);
    flush_page(fbmem, fix.line_length * FB_H * pages);
}

static void leave(void) { exit(0); }

static void init_fb(void)
{
    char path[256] = "/dev/fb0";
    if (fake) snprintf(path, sizeof path, "%s/fb", fake);
    if ((fb = open(path, O_RDWR)) < 0) die(path);

    if (fake) {
        fix.line_length = FB_W * 4;
        fix.smem_len = fix.line_length * FB_H * 2;
        var.red.offset = 16; var.green.offset = 8; var.blue.offset = 0;
        var.bits_per_pixel = 32; var.xres = FB_W; var.yres = FB_H;
        pages = 2;
    } else {
        if (ioctl(fb, FBIOGET_FSCREENINFO, &fix) || ioctl(fb, FBIOGET_VSCREENINFO, &var)) die("fb info");
        // Same sequence as the vendor SDL driver: opaque alpha, two pages, unblank.
        var.transp.length = 8;
        var.xoffset = var.yoffset = 0;
        var.yres_virtual = var.yres * 2;
        if (ioctl(fb, FBIOPUT_VSCREENINFO, &var) == 0) {
            pages = 2;
        } else {
            var.yres_virtual = var.yres;
            if (ioctl(fb, FBIOPUT_VSCREENINFO, &var)) die("fb mode");
        }
        if (ioctl(fb, FBIOGET_FSCREENINFO, &fix) || ioctl(fb, FBIOGET_VSCREENINFO, &var)) die("fb info");
        if (var.yres_virtual < var.yres * 2) pages = 1;
    }
    printf("namco: fb %ux%u virtual_y %u bpp %u stride %u smem %u rgb %u/%u/%u pages %d\n",
           var.xres, var.yres, var.yres_virtual, var.bits_per_pixel, fix.line_length, fix.smem_len,
           var.red.offset, var.green.offset, var.blue.offset, pages);
    if (var.xres != FB_W || var.yres != FB_H || var.bits_per_pixel != 32 || fix.line_length < FB_W * 4 ||
        fix.smem_len < fix.line_length * FB_H * pages) { errno = EINVAL; die("unexpected fb layout"); }

    size_t len = fix.line_length * FB_H * pages;
    fbmem = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (fbmem == MAP_FAILED) die("fb mmap");
    for (size_t i = 0; i < len; i += 4) *(uint32_t *)(fbmem + i) = 0xff000000u;
    flush_page(fbmem, len);
    if (!fake) ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
    back = pages - 1;
}

static void init_mcu(void)
{
    char path[256] = "/dev/dfjy_mcu";
    if (fake) snprintf(path, sizeof path, "%s/mcu", fake);
    int fd = open(path, O_RDONLY);
    if (fd < 0) die(path);
    void *p = mmap(NULL, getpagesize(), PROT_READ, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) die("mcu mmap");
    mcu = p;
}

void DG_Init(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    fake = getenv("DOOM_FAKE");
    init_fb();
    init_mcu();
    // I_Quit() runs these last-registered first but does not always exit by itself.
    atexit(clear_screen);
    I_AtExit(leave, true);
}

// ---- picture: 320x200 -> 240x180, area-weighted across, linear down ----

static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t wb)   // wb: 0..16
{
    uint32_t wa = 16 - wb;
    uint32_t rb = (((a & 0xff00ff) * wa + (b & 0xff00ff) * wb) >> 4) & 0xff00ff;
    uint32_t g  = (((a & 0x00ff00) * wa + (b & 0x00ff00) * wb) >> 4) & 0x00ff00;
    return rb | g;
}

void DG_DrawFrame(void)
{
    static uint32_t line[2][OUT_W];
    static uint32_t frames, t0;
    int have[2] = { -1, -1 };
    uint8_t *page = fbmem + back * fix.line_length * FB_H;
    uint8_t *out = page + (FB_H - OUT_H) / 2 * fix.line_length;
    int ro = var.red.offset, go = var.green.offset, bo = var.blue.offset;
    int native = ro == 16 && go == 8 && bo == 0;

    for (int y = 0; y < OUT_H; y++, out += fix.line_length) {
        int pos = y * (SRC_H - 1) * 16 / (OUT_H - 1), sy = pos >> 4, frac = pos & 15;
        for (int k = 0; k < 2; k++) {
            int r = sy + k;
            if (r > SRC_H - 1) r = SRC_H - 1;
            if (have[r & 1] == r) continue;
            const uint32_t *s = (const uint32_t *)DG_ScreenBuffer + r * SRC_W;
            uint32_t *d = line[r & 1];
            for (int x = 0; x < OUT_W; x += 3, s += 4, d += 3) {
                d[0] = mix(s[0], s[1], 4);
                d[1] = mix(s[1], s[2], 8);
                d[2] = mix(s[2], s[3], 12);
            }
            have[r & 1] = r;
        }
        const uint32_t *a = line[sy & 1], *b = line[(sy + 1 > SRC_H - 1 ? SRC_H - 1 : sy + 1) & 1];
        // The panel shows each framebuffer row right to left, so write it mirrored.
        uint32_t *o = (uint32_t *)out + OUT_W - 1;
        for (int x = 0; x < OUT_W; x++) {
            uint32_t p = frac ? mix(a[x], b[x], frac) : a[x];
            o[-x] = 0xff000000u | (native ? p & 0xffffff
                 : ((p >> 16 & 255) << ro | (p >> 8 & 255) << go | (p & 255) << bo));
        }
    }
    flush_page(page, fix.line_length * FB_H);
    if (pages == 2) {
        var.yoffset = back * FB_H;
        if (!fake) ioctl(fb, FBIOPAN_DISPLAY, &var);
        back ^= 1;
    }

    if (frames++ == 0) t0 = DG_GetTicksMs();
    else if (frames % 350 == 1) {
        uint32_t now = DG_GetTicksMs();
        printf("namco: %.1f fps\n", 350000.0 / (now - t0 ? now - t0 : 1));
        t0 = now;
    }
}

// ---- buttons ----

enum { P1 = 1, SYS1 = 2, P2 = 7, SYS2 = 8 };
enum { UP = 0x01, DOWN = 0x02, LEFT = 0x04, RIGHT = 0x08, B1 = 0x10, B2 = 0x20, B3 = 0x40, START = 0x01, COIN = 0x02 };

static const struct { uint8_t byte, mask; } btn[] = {
    { P1, UP }, { P1, DOWN }, { P1, LEFT }, { P1, RIGHT }, { P1, B1 }, { P1, B2 }, { P1, B3 },
    { SYS1, START }, { SYS1, COIN }, { SYS2, START },
};
#define NBTN (sizeof btn / sizeof *btn)
enum { I_UP, I_DOWN, I_LEFT, I_RIGHT, I_B1, I_B2, I_B3, I_START, I_COIN, I_START2 };

static struct { uint8_t pressed, key; } q[64];
static unsigned qh, qt;
static uint8_t held[NBTN];      // key sent on press, so the release always matches
static int coin_used;

static void push(int pressed, uint8_t key)
{
    if (qh - qt < 64) { q[qh % 64].pressed = pressed; q[qh++ % 64].key = key; }
}

static uint8_t key_for(int i, int coin)
{
    if (messageToPrint && messageNeedsInput) {
        if (i == I_B1) return 'y';
        if (i == I_B2) return 'n';
    }
    if (menuactive) {
        if (i == I_B1) return KEY_ENTER;
        if (i == I_B2) return KEY_BACKSPACE;
    }
    switch (i) {
    case I_UP:     return KEY_UPARROW;
    case I_DOWN:   return KEY_DOWNARROW;
    case I_LEFT:   return coin && !menuactive ? KEY_STRAFE_L : KEY_LEFTARROW;
    case I_RIGHT:  return coin && !menuactive ? KEY_STRAFE_R : KEY_RIGHTARROW;
    case I_B1:     return KEY_FIRE;
    case I_B2:     return KEY_USE;
    case I_B3:     return ']';
    case I_START:  return KEY_ESCAPE;
    case I_START2: return KEY_TAB;
    }
    return 0;
}

static void poll_buttons(void)
{
    static int logged;
    for (int i = 0; i < 14; i++) cur[i] = mcu[i];
    if (!memcmp(cur, prev, 14)) return;
    if (logged < 400 && memcmp(cur + 1, prev + 1, 13)) {   // byte 0 changes on its own
        logged++;
        printf("mcu %u:", DG_GetTicksMs());
        for (int i = 0; i < 14; i++) printf(" %02x", cur[i]);
        printf("\n");
    }
    int coin = !!(cur[SYS1] & COIN);
    for (unsigned i = 0; i < NBTN; i++) {
        int now = !!(cur[btn[i].byte] & btn[i].mask), was = !!(prev[btn[i].byte] & btn[i].mask);
        if (now == was) continue;
        if (i == I_COIN) {              // tap: next weapon; hold with left/right: strafe
            if (now) coin_used = 0;
            else if (!coin_used && !menuactive) { push(1, ']'); push(0, ']'); }
        } else if (now) {
            if (coin) coin_used = 1;
            if ((held[i] = key_for(i, coin))) push(1, held[i]);
        } else if (held[i]) {
            push(0, held[i]);
            held[i] = 0;
        }
    }
    memcpy(prev, cur, 14);
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    // Set here, not in DG_Init, because Doom loads its config in between.
    key_nextweapon = ']';
    joybspeed = 32;                     // out of range means "always run"

    if (qh == qt) poll_buttons();
    if (qh == qt) return 0;
    *pressed = q[qt % 64].pressed;
    *key = q[qt++ % 64].key;
    return 1;
}

// ---- time ----

uint32_t DG_GetTicksMs(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec * 1000u + t.tv_nsec / 1000000;
}

void DG_SleepMs(uint32_t ms) { usleep(ms * 1000); }
void DG_SetWindowTitle(const char *title) { (void)title; }

int main(int argc, char **argv)
{
    doomgeneric_Create(argc, argv);
    for (;;) doomgeneric_Tick();
}
