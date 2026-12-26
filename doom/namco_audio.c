// Sound for the console port: ALSA kernel PCM output, Doom effects mixer, and the OPL
// layer that Chocolate Doom's i_oplmusic.c expects. No alsa-lib or SDL needed.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <sound/asound.h>

#if !defined AUDIO_TEST && !defined PCM_ONLY
#include "doomtype.h"
#include "i_sound.h"
#include "m_misc.h"
#include "w_wad.h"
#include "z_zone.h"
#include "dbopl.h"
#include "opl.h"
#include "opl_queue.h"
#endif

#define PERIOD 512
static int pcm = -1, rate, chans;
static unsigned period, bufsize;

// ---- ALSA through ioctls ----

static struct snd_interval *ival(struct snd_pcm_hw_params *p, int n)
{
    return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
}

static void mask1(struct snd_pcm_hw_params *p, int n, unsigned v)
{
    struct snd_mask *m = &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];
    memset(m, 0, sizeof *m);
    m->bits[v >> 5] = 1u << (v & 31);
}

static void fixed(struct snd_pcm_hw_params *p, int n, unsigned v)
{
    ival(p, n)->min = ival(p, n)->max = v;
    ival(p, n)->integer = 1;
}

static int setup(int fd, int r, int ch, int strict)
{
    struct snd_pcm_hw_params p;
    memset(&p, 0, sizeof p);
    for (unsigned i = 0; i < sizeof p.masks / sizeof *p.masks; i++) memset(&p.masks[i], 0xff, sizeof p.masks[i]);
    for (unsigned i = 0; i < sizeof p.intervals / sizeof *p.intervals; i++) p.intervals[i].max = ~0u;
    p.rmask = ~0u;
    p.info = ~0u;
    mask1(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    mask1(&p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
    mask1(&p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    fixed(&p, SNDRV_PCM_HW_PARAM_CHANNELS, ch);
    fixed(&p, SNDRV_PCM_HW_PARAM_RATE, r);
    ival(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min = PERIOD;
    if (strict) fixed(&p, SNDRV_PCM_HW_PARAM_PERIODS, 4);
    else ival(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->max = 8192;
    if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &p)) return -1;
    period = ival(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min;
    bufsize = ival(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min;
    rate = r;
    chans = ch;
    return ioctl(fd, SNDRV_PCM_IOCTL_PREPARE);
}

static int pcm_open(const char *path)
{
    static const int rates[] = { 48000, 44100, 32000, 22050 };
    int fd = -1;
    // The stock menu may still be letting go of the device, so retry briefly.
    for (int i = 0; i < 20; i++) {
        fd = open(path, O_RDWR | O_NONBLOCK);
        if (fd >= 0 || (errno != EBUSY && errno != EAGAIN)) break;
        usleep(100000);
    }
    if (fd < 0) { printf("audio: %s: %s\n", path, strerror(errno)); return -1; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    for (int strict = 1; strict >= 0; strict--)
        for (unsigned r = 0; r < sizeof rates / sizeof *rates; r++)
            for (int ch = 2; ch >= 1; ch--)
                if (!setup(fd, rates[r], ch, strict)) {
                    printf("audio: %s %d Hz, %d ch, period %u, buffer %u\n", path, rate, chans, period, bufsize);
                    return fd;
                }
    printf("audio: %s: no usable format: %s\n", path, strerror(errno));
    close(fd);
    return -1;
}

static unsigned underruns;

static int pcm_write(const int16_t *b, unsigned frames)
{
    while (frames) {
        struct snd_xferi x = { .buf = (void *)b, .frames = frames };
        if (ioctl(pcm, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) == 0) {
            if (x.result <= 0) return -1;
            b += x.result * chans;
            frames -= x.result;
        } else if (errno == EPIPE) {
            underruns++;
            if (ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE)) return -1;
        } else if (errno != EINTR && errno != EAGAIN) {
            return -1;
        }
    }
    return 0;
}

#if !defined AUDIO_TEST && !defined PCM_ONLY

// ---- effects ----

int use_libsamplerate = 0;            // config names i_sound.c expects
float libsamplerate_scale = 0.65f;

typedef struct { uint32_t rate, len; uint8_t data[]; } sample_t;
static struct { const sample_t *s; uint32_t pos, frac, step; int vol; } chan[16];
#define NCHAN 16
static pthread_mutex_t sfx_lock = PTHREAD_MUTEX_INITIALIZER;
static boolean prefix;
static const char *fake;
static FILE *fakeout;

static int start_output(void);

static const sample_t *load(sfxinfo_t *fx)
{
    if (fx->driver_data) return fx->driver_data;
    int n = W_LumpLength(fx->lumpnum);
    const uint8_t *d = W_CacheLumpNum(fx->lumpnum, PU_STATIC);
    sample_t *s = NULL;
    if (n > 48 && d[0] == 3 && d[1] == 0) {
        uint32_t r = d[2] | d[3] << 8, len = d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24;
        // DMX pads the data with 16 bytes at each end.
        if (r && len <= (uint32_t)n - 8 && len > 48 && (s = malloc(sizeof *s + len - 32))) {
            s->rate = r;
            s->len = len - 32;
            memcpy(s->data, d + 24, s->len);
        }
    }
    W_ReleaseLumpNum(fx->lumpnum);
    return fx->driver_data = s;
}

static boolean sfx_init(boolean use_prefix) { prefix = use_prefix; return start_output(); }
static void sfx_none(void) {}

static int sfx_lump(sfxinfo_t *fx)
{
    char name[9];
    if (fx->link) fx = fx->link;
    M_snprintf(name, sizeof name, prefix ? "ds%s" : "%s", fx->name);
    return W_CheckNumForName(name);
}

static void sfx_params(int c, int vol, int sep)
{
    (void)sep;      // one speaker
    if (c < 0 || c >= NCHAN) return;
    pthread_mutex_lock(&sfx_lock);
    chan[c].vol = vol;
    pthread_mutex_unlock(&sfx_lock);
}

static int sfx_start(sfxinfo_t *fx, int c, int vol, int sep)
{
    const sample_t *s;
    (void)sep;
    if (c < 0 || c >= NCHAN || fx->lumpnum < 0 || !(s = load(fx))) return -1;
    pthread_mutex_lock(&sfx_lock);
    chan[c].s = s;
    chan[c].pos = chan[c].frac = 0;
    chan[c].step = ((uint64_t)s->rate << 16) / rate;
    chan[c].vol = vol;
    pthread_mutex_unlock(&sfx_lock);
    return c;
}

static void sfx_stop(int c)
{
    if (c < 0 || c >= NCHAN) return;
    pthread_mutex_lock(&sfx_lock);
    chan[c].s = NULL;
    pthread_mutex_unlock(&sfx_lock);
}

static boolean sfx_playing(int c) { return c >= 0 && c < NCHAN && chan[c].s != NULL; }
static void sfx_cache(sfxinfo_t *s, int n) { (void)s; (void)n; }

static snddevice_t devs[] = { SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER,
                              SNDDEVICE_SOUNDCANVAS, SNDDEVICE_AWE32 };
sound_module_t DG_sound_module = { devs, arrlen(devs), sfx_init, sfx_none, sfx_lump, sfx_none,
                                   sfx_params, sfx_start, sfx_stop, sfx_playing, sfx_cache };

static void mix_sfx(int32_t *out, int n)
{
    pthread_mutex_lock(&sfx_lock);
    for (int c = 0; c < NCHAN; c++) {
        const sample_t *s = chan[c].s;
        if (!s) continue;
        uint32_t pos = chan[c].pos, frac = chan[c].frac, step = chan[c].step;
        int vol = chan[c].vol, i;
        for (i = 0; i < n && pos < s->len; i++) {
            int a = s->data[pos] - 128, b = pos + 1 < s->len ? s->data[pos + 1] - 128 : 0;
            int v = (a << 8) + (((b - a) * (int)(frac >> 8)));
            out[i] += v * vol / 170;
            frac += step;
            pos += frac >> 16;
            frac &= 0xffff;
        }
        if (pos >= s->len) chan[c].s = NULL;
        chan[c].pos = pos;
        chan[c].frac = frac;
    }
    pthread_mutex_unlock(&sfx_lock);
}

// ---- OPL2, emulated with DBOPL and timed by the number of samples rendered ----

static pthread_mutex_t opl_lock;
static Chip chip;
static opl_callback_queue_t *queue;
static uint64_t now_us, paused_us, rem;
static int opl_on, opl_paused;

void OPL_SetSampleRate(unsigned int r) { (void)r; }
void OPL_Lock(void) { pthread_mutex_lock(&opl_lock); }
void OPL_Unlock(void) { pthread_mutex_unlock(&opl_lock); }

opl_init_result_t OPL_Init(unsigned int port)
{
    pthread_mutexattr_t a;
    (void)port;
    if (!start_output()) return OPL_INIT_NONE;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&opl_lock, &a);
    queue = OPL_Queue_Create();
    DBOPL_InitTables();
    Chip__Chip(&chip);
    Chip__Setup(&chip, rate);
    __atomic_store_n(&opl_on, 1, __ATOMIC_RELEASE);
    return OPL_INIT_OPL2;
}

void OPL_Shutdown(void)
{
    if (!opl_on) return;
    OPL_Lock();
    opl_on = 0;
    OPL_Unlock();
}

void OPL_WriteRegister(int reg, int value)
{
    OPL_Lock();
    Chip__WriteReg(&chip, reg, value);
    OPL_Unlock();
}

void OPL_InitRegisters(int opl3)
{
    int r;
    (void)opl3;
    for (r = OPL_REGS_LEVEL; r <= OPL_REGS_LEVEL + OPL_NUM_OPERATORS; ++r) OPL_WriteRegister(r, 0x3f);
    for (r = OPL_REGS_ATTACK; r <= OPL_REGS_WAVEFORM + OPL_NUM_OPERATORS; ++r) OPL_WriteRegister(r, 0);
    for (r = 1; r < OPL_REGS_LEVEL; ++r) OPL_WriteRegister(r, 0);
    OPL_WriteRegister(OPL_REG_WAVEFORM_ENABLE, 0x20);
    OPL_WriteRegister(OPL_REG_FM_MODE, 0x40);
}

void OPL_SetCallback(uint64_t us, opl_callback_t cb, void *data)
{
    OPL_Lock();
    OPL_Queue_Push(queue, cb, data, now_us - paused_us + us);
    OPL_Unlock();
}

void OPL_ClearCallbacks(void) { OPL_Lock(); OPL_Queue_Clear(queue); OPL_Unlock(); }
void OPL_SetPaused(int p) { OPL_Lock(); opl_paused = p; OPL_Unlock(); }

void OPL_AdjustCallbacks(float v)
{
    OPL_Lock();
    OPL_Queue_AdjustCallbacks(queue, now_us - paused_us, v);
    OPL_Unlock();
}

static void mix_opl(int32_t *out, int n)
{
    static Bit32s tmp[8192];
    if (!__atomic_load_n(&opl_on, __ATOMIC_ACQUIRE)) return;
    OPL_Lock();
    for (int done = 0; done < n && opl_on;) {
        int k = n - done;
        if (!opl_paused && !OPL_Queue_IsEmpty(queue)) {
            uint64_t due = OPL_Queue_Peek(queue) + paused_us;
            uint64_t left = due > now_us ? ((due - now_us) * rate + 999999) / 1000000 : 0;
            if (left < (uint64_t)k) k = left;
        }
        if (k) {
            Chip__GenerateBlock2(&chip, k, tmp);
            for (int i = 0; i < k; i++) out[done + i] += tmp[i] * 4;     // raw OPL is far quieter than the effects
            uint64_t t = (uint64_t)k * 1000000 + rem;
            now_us += t / rate;
            if (opl_paused) paused_us += t / rate;
            rem = t % rate;
            done += k;
        }
        opl_callback_t cb;
        void *data;
        while (!opl_paused && !OPL_Queue_IsEmpty(queue) && now_us >= OPL_Queue_Peek(queue) + paused_us &&
               OPL_Queue_Pop(queue, &cb, &data))
            cb(data);
    }
    OPL_Unlock();
}

// ---- output thread ----

static void *run(void *arg)
{
    static int32_t acc[8192];
    static int16_t out[8192 * 2];
    uint64_t frames = 0, t0 = 0, report = rate * 10ull;
    int peak = 0;
    (void)arg;
    if (!fake) pcm_write(out, bufsize);
    for (;;) {
        memset(acc, 0, period * sizeof *acc);
        mix_opl(acc, period);
        mix_sfx(acc, period);
        for (unsigned i = 0; i < period; i++) {
            int v = acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i];
            if (abs(v) > peak) peak = abs(v);
            for (int c = 0; c < chans; c++) out[i * chans + c] = v;
        }
        if (fake) {
            fwrite(out, 2 * chans, period, fakeout);
            usleep(period * 1000000ull / rate);
        } else if (pcm_write(out, period)) {
            printf("audio: write failed: %s\n", strerror(errno));
            return NULL;
        }
        frames += period;
        if (frames >= report) {
            struct timespec t;
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
            uint64_t us = t.tv_sec * 1000000ull + t.tv_nsec / 1000;
            printf("audio: cpu %.1f%%, peak %d, underruns %u\n", (us - t0) / 100000.0, peak, underruns);
            t0 = us;
            peak = 0;
            report += rate * 10ull;
            if (frames > rate * 60ull) report += rate * 50ull;
        }
    }
}

static int start_output(void)
{
    static int state;       // 0 untried, 1 running, -1 failed
    pthread_t th;
    if (state) return state > 0;
    state = -1;
    if ((fake = getenv("DOOM_FAKE"))) {
        char path[256];
        snprintf(path, sizeof path, "%s/audio.raw", fake);
        if (!(fakeout = fopen(path, "wb"))) return 0;
        rate = 48000; chans = 2; period = PERIOD; bufsize = PERIOD * 4;
    } else {
        for (int i = 0; i < 8 && pcm < 0; i++) {
            char path[32];
            snprintf(path, sizeof path, "/dev/snd/pcmC%dD%dp", i / 4, i % 4);
            if (i == 0 || access(path, F_OK) == 0) pcm = pcm_open(path);
        }
        if (pcm < 0) return 0;
        if (period > 8192 || bufsize > 8192) { printf("audio: buffer too large\n"); return 0; }
    }
    if (pthread_create(&th, NULL, run, NULL)) return 0;
    struct sched_param sp = { .sched_priority = 10 };
    if (!fake && pthread_setschedparam(th, SCHED_FIFO, &sp)) printf("audio: no realtime priority\n");
    state = 1;
    return 1;
}

#elif defined AUDIO_TEST   //: open a real device and play one second of silence

int main(int argc, char **argv)
{
    static int16_t z[8192 * 2];
    struct timespec a, b;
    if (argc < 2 || (pcm = pcm_open(argv[1])) < 0) return 1;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < rate; i += period) if (pcm_write(z, period)) { perror("write"); return 1; }
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("wrote 1 s of silence in %.2f s, underruns %u\n", b.tv_sec - a.tv_sec + (b.tv_nsec - a.tv_nsec) / 1e9, underruns);
    return 0;
}
#endif
