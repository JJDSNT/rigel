/* The sampled output: its clock, its spectrum, its level and its queue. */
#include "core/rigel_context.h"
#include "rigel/rigel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 48000u
#define SECOND 3546895u     /* PAL colour clocks */

static rigel_u8 ram[0x80000];
static int failures;

#define CHECK(condition) do { \
    if (!(condition)) { \
        printf("%s:%d: %s\n", __func__, __LINE__, #condition); \
        failures++; \
    } } while (0)

static rigel_u16 read16(void *opaque, rigel_u32 address)
{
    (void)opaque;
    return (rigel_u16)(ram[address] << 8 | ram[address + 1u]);
}

static void quiet(const rigel_log_event_t *event, void *opaque)
{
    (void)event; (void)opaque;
}

static void write16(void *opaque, rigel_u32 address, rigel_u16 value)
{
    (void)opaque; (void)address; (void)value;
}

static RigelContext *create(rigel_u32 rate)
{
    rigel_config_t config = { 0 };
    RigelContext *ctx;

    config.chipset_model = RIGEL_CHIPSET_ECS;
    config.video_std = RIGEL_VIDEO_PAL;
    config.chip_ram_size = sizeof(ram);
    config.chip_ram.read16 = read16;
    config.chip_ram.write16 = write16;
    config.log_event_fn = quiet;            /* millions of trace events */
    ctx = rigel_create(&config);
    if (rate != 0) {
        CHECK(rigel_audio_set_rate(ctx, rate));
    }
    return ctx;
}

/* A block of `words` words that loops, on the channels in the mask. */
static void play(RigelContext *ctx, unsigned mask, rigel_u16 words, rigel_u16 period, rigel_u16 volume)
{
    unsigned n;

    for (n = 0; n < 4; ++n) {
        rigel_custom_write16(ctx, 0x0a0u + n * 16u, 0);
        rigel_custom_write16(ctx, 0x0a2u + n * 16u, 0x1000);
        rigel_custom_write16(ctx, 0x0a4u + n * 16u, words);
        rigel_custom_write16(ctx, 0x0a6u + n * 16u, period);
        rigel_custom_write16(ctx, 0x0a8u + n * 16u, volume);
    }
    rigel_custom_write16(ctx, 0x096u, (rigel_u16)(0x8200u | mask));
}

static rigel_u32 collect(RigelContext *ctx, rigel_i16 *out, rigel_u32 frames, unsigned step)
{
    rigel_u32 count = 0;

    while (count < frames) {
        rigel_step(ctx, step);
        count += rigel_audio_read(ctx, out + count * 2u, frames - count);
    }
    return count;
}

/* Amplitude of one frequency on one side, by correlation under a window. */
static double tone(const rigel_i16 *samples, unsigned frames, unsigned side, double hz)
{
    double re = 0, im = 0, weight = 0;
    unsigned i;

    for (i = 0; i < frames; ++i) {
        double w = 0.5 - 0.5 * cos(6.283185307179586 * i / frames);
        double a = 6.283185307179586 * hz * i / RATE;

        re += w * samples[i * 2u + side] * cos(a);
        im += w * samples[i * 2u + side] * sin(a);
        weight += w;
    }
    return 2 * sqrt(re * re + im * im) / weight;
}

/* The number of frames is the elapsed colour clocks times the rate, exactly. */
static void frames_follow_the_colour_clock(void)
{
    RigelContext *ctx = create(RATE);
    static rigel_i16 out[2 * 8192];
    rigel_u64 total = 0;
    unsigned i;

    for (i = 0; i < 75; ++i) {              /* PAL frames */
        rigel_step(ctx, 70824);
        total += rigel_audio_read(ctx, out, 8192);
        CHECK(total == rigel_get_time(ctx) * 2u * RATE / 7093790u);
    }
    CHECK(rigel_audio_lost(ctx) == 0);
    rigel_destroy(ctx);
}

/* The size of the steps must not be heard. */
static void steps_do_not_matter(void)
{
    static rigel_i16 a[2 * 6000], b[2 * 6000];
    static const unsigned steps[] = { 13, 227, 5000 };
    unsigned i;

    for (i = 0; i < 256; ++i) {
        ram[0x1000 + i] = (rigel_u8)(i * 73);
    }
    {
        RigelContext *ctx = create(RATE);
        play(ctx, 0xf, 100, 203, 50);
        collect(ctx, a, 6000, 1);
        rigel_destroy(ctx);
    }
    for (i = 0; i < 3; ++i) {
        RigelContext *ctx = create(RATE);
        play(ctx, 0xf, 100, 203, 50);
        collect(ctx, b, 6000, steps[i]);
        rigel_destroy(ctx);
        CHECK(memcmp(a, b, sizeof(a)) == 0);
    }
}

/* A square wave: pitch, side, level, and no harmonic folded back. Nearly all
 * are below -98 dB; those beside 192 kHz, where the averaging repeats, reach
 * -50 dB, about the noise of an 8 bit sample. */
static void square_wave_is_clean(void)
{
    enum { FRAMES = 24000 };
    static rigel_i16 out[2 * FRAMES];
    RigelContext *ctx = create(RATE);
    double hz = SECOND / (4.0 * 124), main_tone, expected;
    int harmonic;

    ram[0x1000] = 127; ram[0x1001] = 127; ram[0x1002] = 0x81; ram[0x1003] = 0x81;
    play(ctx, 0x1, 2, 124, 64);
    collect(ctx, out, 2000, 100);           /* the start */
    collect(ctx, out, FRAMES, 100);
    main_tone = tone(out, FRAMES, 0, hz);
    expected = 127.0 * 64 * 4 / 3.14159265 * 32767 / (16384 * 1.5221);
    CHECK(fabs(20 * log10(main_tone / expected)) < 0.2);
    CHECK(tone(out, FRAMES, 1, hz) < 1);
    for (harmonic = 5; harmonic <= 41; harmonic += 2) {
        double folded = fmod(harmonic * hz, RATE);

        if (folded > RATE / 2.0) {
            folded = RATE - folded;
        }
        if (fabs(folded - hz) > 100 && fabs(folded - 3 * hz) > 100 && folded > 20) {
            CHECK(20 * log10((tone(out, FRAMES, 0, folded) + 1e-9) / main_tone) < -48);
        }
    }
    rigel_destroy(ctx);
}

/* Everything at full volume, with the edges that overshoot most. */
static void loudest_signal_is_not_clipped(void)
{
    static rigel_i16 out[2 * 12000];
    RigelContext *ctx = create(RATE);
    unsigned i;
    int peak = 0;

    srand(1);
    for (i = 0; i < 0x4000; ++i) {
        ram[0x1000 + i] = rand() & 0x400 ? 0x7f : 0x80;
    }
    play(ctx, 0xf, 0x2000, 124, 64);
    collect(ctx, out, 12000, 500);
    for (i = 0; i < 2 * 12000; ++i) {
        if (abs(out[i]) > peak) {
            peak = abs(out[i]);
        }
    }
    CHECK(peak > 21500 && peak < 32767);
    rigel_destroy(ctx);
}

/* The LED's filter follows CIA-A, unless the host leaves it out. */
static void led_filter_follows_the_cia(void)
{
    enum { FRAMES = 12000 };
    static rigel_i16 out[2 * FRAMES];
    RigelContext *ctx = create(RATE);
    double hz = SECOND / (4.0 * 124), open, filtered, db;

    ram[0x1000] = 64; ram[0x1001] = 64; ram[0x1002] = 0xc0; ram[0x1003] = 0xc0;
    play(ctx, 0x1, 2, 124, 64);
    rigel_mmio_write(ctx, 0xbfe201u, 1, 3);
    rigel_mmio_write(ctx, 0xbfe001u, 1, 2);     /* LED dim: filter off */
    collect(ctx, out, 2000, 100);
    collect(ctx, out, FRAMES, 100);
    open = tone(out, FRAMES, 0, hz);
    rigel_mmio_write(ctx, 0xbfe001u, 1, 0);     /* LED bright: filter on */
    collect(ctx, out, 2000, 100);
    collect(ctx, out, FRAMES, 100);
    filtered = tone(out, FRAMES, 0, hz);
    db = 20 * log10(filtered / open);
    CHECK(db < -13 && db > -17);                /* 7151 Hz: 14.6 dB in theory */
    rigel_audio_allow_led_filter(ctx, false);
    collect(ctx, out, 2000, 100);
    collect(ctx, out, FRAMES, 100);
    CHECK(fabs(tone(out, FRAMES, 0, hz) / open - 1) < 0.01);
    rigel_destroy(ctx);
}

/* A host follows its sound card by changing the rate a little, unheard. */
static void rate_changes_are_smooth(void)
{
    static rigel_i16 out[2 * 1000];
    RigelContext *ctx = create(44100);
    rigel_u64 produced = 0;
    unsigned i, n;
    int worst = 0, previous = 0;

    for (i = 0; i < 64; ++i) {                  /* 554 Hz: smooth by itself */
        ram[0x1000 + i] = (rigel_u8)(int)lround(100 * sin(6.283185307179586 * i / 64));
    }
    play(ctx, 0x1, 32, 124, 64);
    for (i = 0; i < 60; ++i) {
        rigel_u32 rate = i % 2 ? 45202 : 42998;

        CHECK(rigel_audio_set_rate(ctx, rate));
        rigel_step(ctx, 35469);                 /* 1/100 second */
        n = rigel_audio_read(ctx, out, 1000);
        CHECK(abs((int)n - (int)rate / 100) <= 1);
        produced += n;
        for (unsigned k = 0; k < n; ++k) {
            if (i > 1 && abs(out[k * 2] - previous) > worst) {
                worst = abs(out[k * 2] - previous);
            }
            previous = out[k * 2];
        }
    }
    CHECK(produced > 26400 && produced < 26520);
    /* The steepest slope of the sine, plus the staircase's own edges. */
    CHECK(worst > 0 && worst < 1100);
    rigel_destroy(ctx);
}

static void queue_and_configuration(void)
{
    static rigel_i16 out[2 * 8192];
    RigelContext *ctx = create(0);

    rigel_step(ctx, 100000);
    CHECK(rigel_audio_available(ctx) == 0);
    CHECK(!rigel_audio_set_rate(ctx, 1000) && !rigel_audio_set_rate(ctx, 1000000));
    CHECK(rigel_audio_set_rate(ctx, RATE));
    rigel_step(ctx, SECOND / 2);                /* 24000 frames, 8192 kept */
    CHECK(rigel_audio_available(ctx) == 8192);
    CHECK(rigel_audio_lost(ctx) + 8192 == (rigel_u64)(SECOND / 2) * 2 * RATE / 7093790u);
    CHECK(rigel_audio_read(ctx, out, 100) == 100);
    CHECK(rigel_audio_available(ctx) == 8092);
    rigel_reset(ctx);
    CHECK(rigel_audio_available(ctx) == 0 && rigel_audio_lost(ctx) == 0);
    rigel_step(ctx, SECOND / 100);
    CHECK(rigel_audio_available(ctx) >= 479);   /* the rate survives a reset */
    CHECK(rigel_audio_read(NULL, out, 1) == 0 && !rigel_audio_set_rate(NULL, RATE));
    rigel_destroy(ctx);
}

int main(void)
{
    frames_follow_the_colour_clock();
    steps_do_not_matter();
    square_wave_is_clean();
    loudest_signal_is_not_clipped();
    led_filter_follows_the_cia();
    rate_changes_are_smooth();
    queue_and_configuration();
    return failures != 0;
}
