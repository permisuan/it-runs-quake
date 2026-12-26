// quakegeneric platform layer: My Arcade Micro Player Max (HiChip HC16xx, 240x320 fb0).
// Set QUAKE_FAKE=<dir> to use plain files instead of the devices (for testing under qemu).
#define PCM_ONLY
#include "namco_audio.c"

#include <linux/fb.h>
#include <signal.h>
#include <sys/cachectl.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include "quakedef.h"
#include "quakegeneric.h"

#define SRC_W QUAKEGENERIC_RES_X    // 320x240
#define OUT_W 240
#define OUT_H 180
#define FB_W 240
#define FB_H 320

static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;
static int fbfd = -1, pages = 1, back, drawn;
static uint8_t *fbmem;
static const volatile uint8_t *mcu;
static const char *fake;
static uint32_t pal[256];

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

double Sys_FloatTime(void)
{
    static double t0;
    if (!t0) t0 = now() - 1;
    return now() - t0;
}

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
    if (!fbmem) return;
    memset(fbmem, 0, fix.line_length * FB_H * pages);
    flush_page(fbmem, fix.line_length * FB_H * pages);
}

static void init_fb(void)
{
    char path[256] = "/dev/fb0";
    if (fake) snprintf(path, sizeof path, "%s/fb", fake);
    if ((fbfd = open(path, O_RDWR)) < 0) die(path);
    if (fake) {
        fix.line_length = FB_W * 4;
        fix.smem_len = fix.line_length * FB_H * 2;
        var.red.offset = 16; var.green.offset = 8; var.blue.offset = 0;
        var.bits_per_pixel = 32; var.xres = FB_W; var.yres = FB_H;
        pages = 2;
    } else {
        if (ioctl(fbfd, FBIOGET_FSCREENINFO, &fix) || ioctl(fbfd, FBIOGET_VSCREENINFO, &var)) die("fb info");
        var.transp.length = 8;
        var.xoffset = var.yoffset = 0;
        var.yres_virtual = var.yres * 2;
        if (ioctl(fbfd, FBIOPUT_VSCREENINFO, &var) == 0) {
            pages = 2;
        } else {
            var.yres_virtual = var.yres;
            if (ioctl(fbfd, FBIOPUT_VSCREENINFO, &var)) die("fb mode");
        }
        if (ioctl(fbfd, FBIOGET_FSCREENINFO, &fix) || ioctl(fbfd, FBIOGET_VSCREENINFO, &var)) die("fb info");
        if (var.yres_virtual < var.yres * 2) pages = 1;
    }
    if (var.xres != FB_W || var.yres != FB_H || var.bits_per_pixel != 32 || fix.line_length < FB_W * 4 ||
        fix.smem_len < fix.line_length * FB_H * pages) { errno = EINVAL; die("unexpected fb layout"); }
    size_t len = fix.line_length * FB_H * pages;
    fbmem = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) die("fb mmap");
    for (size_t i = 0; i < len; i += 4) *(uint32_t *)(fbmem + i) = 0xff000000u;
    flush_page(fbmem, len);
    if (!fake) ioctl(fbfd, FBIOBLANK, FB_BLANK_UNBLANK);
    back = pages - 1;
}

void QG_Init(void)
{
    char path[256] = "/dev/dfjy_mcu";
    init_fb();
    if (fake) snprintf(path, sizeof path, "%s/mcu", fake);
    int fd = open(path, O_RDONLY);
    if (fd < 0) die(path);
    void *p = mmap(NULL, getpagesize(), PROT_READ, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) die("mcu mmap");
    mcu = p;
}

void QG_Quit(void) {}

// ---- picture: 320x240 paletted -> 240x180, mirrored for the panel ----

void QG_SetPalette(unsigned char p[768])
{
    for (int i = 0; i < 256; i++) pal[i] = p[i * 3] << 16 | p[i * 3 + 1] << 8 | p[i * 3 + 2];
}

static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t wb)   // wb: 0..4
{
    uint32_t wa = 4 - wb;
    uint32_t rb = (((a & 0xff00ff) * wa + (b & 0xff00ff) * wb) >> 2) & 0xff00ff;
    uint32_t g  = (((a & 0x00ff00) * wa + (b & 0x00ff00) * wb) >> 2) & 0x00ff00;
    return rb | g;
}

static double scale_time;

void QG_DrawFrame(void *pixels)
{
    static uint32_t line[4][OUT_W];
    double t0 = now();
    const uint8_t *s = pixels;
    uint8_t *page = fbmem + back * fix.line_length * FB_H;
    uint8_t *out = page + (FB_H - OUT_H) / 2 * fix.line_length;
    int ro = var.red.offset, go = var.green.offset, bo = var.blue.offset;
    int native = ro == 16 && go == 8 && bo == 0;

    // Every 4 source pixels become 3, across and down.
    for (int y = 0; y < OUT_H; y += 3) {
        for (int k = 0; k < 4; k++, s += SRC_W) {
            uint32_t *d = line[k];
            for (const uint8_t *q = s; q < s + SRC_W; q += 4, d += 3) {
                uint32_t a = pal[q[0]], b = pal[q[1]], c = pal[q[2]], e = pal[q[3]];
                d[0] = mix(a, b, 1);
                d[1] = mix(b, c, 2);
                d[2] = mix(c, e, 3);
            }
        }
        for (int k = 0; k < 3; k++, out += fix.line_length) {
            uint32_t *o = (uint32_t *)out + OUT_W - 1;
            const uint32_t *a = line[k], *b = line[k + 1];
            for (int x = 0; x < OUT_W; x++) {
                uint32_t p = mix(a[x], b[x], k + 1);
                o[-x] = 0xff000000u | (native ? p
                      : ((p >> 16 & 255) << ro | (p >> 8 & 255) << go | (p & 255) << bo));
            }
        }
    }
    flush_page(page, fix.line_length * FB_H);
    if (pages == 2) {
        var.yoffset = back * FB_H;
        if (!fake) ioctl(fbfd, FBIOPAN_DISPLAY, &var);
        back ^= 1;
    }
    scale_time += now() - t0;
    drawn++;
}

// ---- buttons ----

enum { P1 = 1, SYS1 = 2, SYS2 = 8 };
enum { I_UP, I_DOWN, I_LEFT, I_RIGHT, I_A, I_B, I_START, I_SELECT, I_START2, NBTN };
static const struct { uint8_t byte, mask; } btn[NBTN] = {
    { P1, 1 }, { P1, 2 }, { P1, 4 }, { P1, 8 }, { P1, 0x10 }, { P1, 0x20 },
    { SYS1, 1 }, { SYS1, 2 }, { SYS2, 1 },
};
static struct { uint8_t down, key; } q[64];
static unsigned qh, qt;
static uint8_t prev[14], held[NBTN];
static int select_used;

extern int m_state;             // menu.c; an anonymous enum there
#define M_QUIT 12

static void push(int down, uint8_t key)
{
    if (key && qh - qt < 64) { q[qh % 64].down = down; q[qh++ % 64].key = key; }
}

static uint8_t key_for(int i, int select)
{
    int menu = key_dest == key_menu;
    if (key_count == -1 || (menu && m_state == M_QUIT)) {       // yes/no question
        if (i == I_A) return 'y';
        if (i == I_B) return 'n';
    }
    if (menu) {
        if (i == I_A) return K_ENTER;
        if (i == I_B) return K_ESCAPE;
        select = 0;
    }
    switch (i) {                // game actions are bound in id1/config.cfg
    case I_UP:     return select ? K_PGUP : K_UPARROW;
    case I_DOWN:   return select ? K_PGDN : K_DOWNARROW;
    case I_LEFT:   return select ? ',' : K_LEFTARROW;
    case I_RIGHT:  return select ? '.' : K_RIGHTARROW;
    case I_A:      return K_CTRL;
    case I_B:      return K_SPACE;
    case I_START:  return K_ESCAPE;
    case I_START2: return K_TAB;
    }
    return 0;
}

static void poll_buttons(void)
{
    uint8_t cur[14];
    for (int i = 0; i < 14; i++) cur[i] = mcu[i];
    int select = !!(cur[SYS1] & 2);
    for (int i = 0; i < NBTN; i++) {
        int is = !!(cur[btn[i].byte] & btn[i].mask), was = !!(prev[btn[i].byte] & btn[i].mask);
        if (is == was) continue;
        if (i == I_SELECT) {    // tap: next weapon; hold with the stick: strafe and look
            if (is) select_used = 0;
            else if (!select_used && key_dest == key_game) { push(1, '/'); push(0, '/'); }
        } else if (is) {
            if (select) select_used = 1;
            push(1, held[i] = key_for(i, select));
        } else {
            push(0, held[i]);
            held[i] = 0;
        }
    }
    memcpy(prev, cur, 14);
}

int QG_GetKey(int *down, int *key)
{
    if (qh == qt) poll_buttons();
    if (qh == qt) return 0;
    *down = q[qt % 64].down;
    *key = q[qt++ % 64].key;
    return 1;
}

void QG_GetMouseMove(int *x, int *y) { *x = *y = 0; }
void QG_GetJoyAxes(float *a) { memset(a, 0, sizeof(float) * QUAKEGENERIC_JOY_MAX_AXES); }

// Yes/no prompts wait inside this call instead of the main loop.
void Sys_SendKeyEvents(void)
{
    int down, key;
    if (!mcu) return;
    if (key_count == -1) usleep(5000);
    while (QG_GetKey(&down, &key)) {
        Key_Event(key, down);
        if (key_count == 0) break;
    }
}

void Sys_mkdir(char *path) { mkdir(path, 0777); }

void Sys_Quit(void)
{
    Host_Shutdown();
    exit(0);
}

// ---- sound: Quake mixes into a ring, a thread plays it ----

#define RING 8192               // 16-bit samples, left and right interleaved
#define MIX_RATE 11025          // the rate of Quake's own sound files
static int16_t ring[RING];
static volatile unsigned ringpos;       // in frames
static FILE *fakeout;
static volatile int playing;

static void *run_audio(void *arg)
{
    static int16_t out[8192 * 2];
    uint32_t frac = 0, step = ((uint64_t)MIX_RATE << 16) / rate;
    unsigned pos = 0, mask = RING / 2 - 1;
    int a = 0, b = 0;
    (void)arg;
    if (!fake) pcm_write(out, bufsize);
    while (playing) {
        for (unsigned i = 0; i < period; i++) {
            int v = a + ((b - a) * (int)(frac >> 4) >> 12);
            for (int c = 0; c < chans; c++) out[i * chans + c] = v;
            frac += step;
            if (frac >> 16) {
                frac &= 0xffff;
                a = b;
                b = (ring[pos * 2] + ring[pos * 2 + 1]) / 2;        // one speaker
                b = b > 32767 ? 32767 : b < -32768 ? -32768 : b;
                ring[pos * 2] = ring[pos * 2 + 1] = 0;                  // silence, not repeats, if Quake stalls
                pos = (pos + 1) & mask;
            }
        }
        ringpos = pos;
        if (fake) {
            fwrite(out, 2 * chans, period, fakeout);
            usleep(period * 1000000ull / rate);
        } else if (pcm_write(out, period)) {
            printf("audio: write failed: %s\n", strerror(errno));
            break;
        }
    }
    return NULL;
}

qboolean SNDDMA_Init(void)
{
    pthread_t th;
    if (fake) {
        char path[256];
        snprintf(path, sizeof path, "%s/audio.raw", fake);
        if (!(fakeout = fopen(path, "wb"))) return false;
        rate = 48000; chans = 2; period = PERIOD; bufsize = PERIOD * 4;
    } else if ((pcm = pcm_open("/dev/snd/pcmC0D0p")) < 0) {
        return false;
    }
    if (period > 8192 || bufsize > 8192) return false;
    shm = &sn;
    shm->splitbuffer = 0;
    shm->samplebits = 16;
    shm->speed = MIX_RATE;
    shm->channels = 2;
    shm->samples = RING;
    shm->samplepos = 0;
    shm->submission_chunk = 1;
    shm->buffer = (unsigned char *)ring;
    playing = 1;
    if (pthread_create(&th, NULL, run_audio, NULL)) return false;
    struct sched_param sp = { .sched_priority = 10 };
    if (!fake) pthread_setschedparam(th, SCHED_FIFO, &sp);
    return true;
}

int SNDDMA_GetDMAPos(void) { return shm->samplepos = ringpos * 2; }
void SNDDMA_Shutdown(void) { playing = 0; }
void SNDDMA_Submit(void) {}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    fake = getenv("QUAKE_FAKE");
    atexit(clear_screen);
    QG_Create(argc, argv);

    double old = now() - 0.1, mark = now();
    int frames = 0;
    for (;;) {
        double t = now();
        drawn = 0;
        QG_Tick(t - old);
        old = t;
        if (!drawn) { usleep(500); continue; }
        if (++frames, t - mark >= 10) {
            printf("namco: %.1f fps, scaling %.1f ms/frame, underruns %u\n",
                   frames / (t - mark), scale_time * 1000 / frames, underruns);
            mark = t; frames = 0; scale_time = 0;
        }
    }
}
