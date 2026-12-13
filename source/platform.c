#include "platform.h"

#include <fat.h>
#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <mbedtls/sha256.h>

static volatile uint32_t vblank_count;
static bool fat_ok;

static void on_vblank(void)
{
    vblank_count++;
}

bool is_dsi(void)
{
    return isDSiMode();
}

void platform_init(void)
{
    irqSet(IRQ_VBLANK, on_vblank);
    irqEnable(IRQ_VBLANK);
    // Free-running 33 MHz timer used for jitter-based entropy
    TIMER_DATA(2) = 0;
    TIMER_CR(2) = TIMER_ENABLE | TIMER_DIV_1;
    if (isDSiMode())
        setCpuClock(true); // 134 MHz
    // libnds' own lid handling sleeps from inside the FIFO interrupt handler
    // while every thread keeps running, which crashed on DSi. platform_lid_check()
    // does it from the main thread instead.
    disableSleep();
    fat_ok = fatInitDefault();
    entropy_stir();
}

uint32_t now_ms(void)
{
    // The DS refreshes at 59.8261 Hz
    return (uint32_t)(((uint64_t)vblank_count * 1000000ULL) / 59826ULL);
}

// keysCurrent() is deprecated because it isn't atomic with scanKeys(); that's
// fine here, only the lid bit is read and it is debounced.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
static bool lid_closed(void)
{
    return (keysCurrent() & KEY_LID) != 0;
}
#pragma GCC diagnostic pop

void platform_lid_check(void)
{
    static int closed_frames;
    if (!lid_closed()) {
        closed_frames = 0;
        return;
    }
    if (++closed_frames < 10)
        return;
    closed_frames = 0;

    // Nothing else runs until the lid opens: this doesn't yield, so the app,
    // engine and network threads are frozen where they are. Interrupts stay
    // on so the ARM7's key updates still arrive.
    if (isDSiMode())
        setCpuClock(false);
    fifoSendValue32(FIFO_PM, PM_REQ_SLEEP); // the ARM7 powers down until the lid opens
    swiDelay(419000);                       // ~100 ms, as libnds does
    while (lid_closed())
        CP15_WaitForInterrupt();
    // Give the ARM7 time to finish waking (it waits 100 ms after the lid IRQ)
    uint32_t vb = vblank_count;
    while (vblank_count - vb < 6)
        CP15_WaitForInterrupt();
    if (isDSiMode())
        setCpuClock(true);
}

void frame_wait(void)
{
    entropy_stir();
    cothread_yield_irq(IRQ_VBLANK);
}

void sleep_ms(uint32_t ms)
{
    uint32_t end = now_ms() + ms;
    while ((int32_t)(end - now_ms()) > 0)
        cothread_yield_irq(IRQ_VBLANK);
}

// --- Entropy ----------------------------------------------------------------
// The DS has no hardware RNG. We hash together everything that is hard to
// predict: high resolution timer values sampled at moments driven by WiFi,
// touch and button interrupts, raw touch ADC noise, the RTC and the MAC.

static uint8_t pool[32];
static uint32_t pool_counter;

void entropy_stir(void)
{
    struct {
        uint32_t counter;
        uint16_t timer;
        uint16_t vcount;
        uint32_t frames;
        uint32_t keys;
        touchPosition touch;
        time_t now;
    } sample;
    sample.counter = pool_counter++;
    sample.timer = TIMER_DATA(2);
    sample.vcount = REG_VCOUNT;
    sample.frames = vblank_count;
    sample.keys = REG_KEYINPUT;
    touchRead(&sample.touch);
    sample.now = time(NULL);

    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, pool, sizeof(pool));
    mbedtls_sha256_update(&ctx, (const unsigned char *)&sample, sizeof(sample));
    mbedtls_sha256_finish(&ctx, pool);
    mbedtls_sha256_free(&ctx);
}

void entropy_get(uint8_t *buf, size_t len)
{
    while (len) {
        // A few stirs with timer jitter between them
        for (int i = 0; i < 4; i++) {
            for (volatile int j = 0; j < (TIMER_DATA(2) & 63); j++)
                ;
            entropy_stir();
        }
        uint8_t out[32];
        mbedtls_sha256_context ctx;
        mbedtls_sha256_init(&ctx);
        mbedtls_sha256_starts(&ctx, 0);
        mbedtls_sha256_update(&ctx, (const unsigned char *)"out", 3);
        mbedtls_sha256_update(&ctx, pool, sizeof(pool));
        mbedtls_sha256_finish(&ctx, out);
        mbedtls_sha256_free(&ctx);
        size_t n = len < sizeof(out) ? len : sizeof(out);
        memcpy(buf, out, n);
        buf += n;
        len -= n;
    }
}

uint32_t random_u32(void)
{
    uint32_t v;
    entropy_get((uint8_t *)&v, sizeof(v));
    return v;
}

// Called by Mbed TLS (MBEDTLS_ENTROPY_HARDWARE_ALT)
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void)data;
    entropy_get(output, len);
    *olen = len;
    return 0;
}

// Called by Mbed TLS (MBEDTLS_PLATFORM_MS_TIME_ALT)
long long mbedtls_ms_time(void)
{
    return (long long)now_ms();
}

// --- Files -----------------------------------------------------------------

bool fs_available(void)
{
    return fat_ok;
}

static FILE *open_any(const char *path, const char *mode)
{
    static const char *prefixes[] = { "", "sd:", "fat:" };
    char full[256];
    for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        snprintf(full, sizeof(full), "%s%s", prefixes[i], path);
        FILE *f = fopen(full, mode);
        if (f)
            return f;
    }
    return NULL;
}

char *file_read_all(const char *path, size_t *len_out)
{
    if (!fat_ok)
        return NULL;
    FILE *f = open_any(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len > 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    char *buf = malloc((size_t)len + 1);
    if (buf && fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    if (buf) {
        buf[len] = 0;
        if (len_out)
            *len_out = (size_t)len;
    }
    return buf;
}

bool file_write_all(const char *path, const void *data, size_t len)
{
    if (!fat_ok)
        return false;
    mkdir("/chessds", 0777);
    FILE *f = open_any(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, len, f) == len;
    fclose(f);
    return ok;
}
