/* Paula's audio channels against the Amiga Hardware Reference Manual, chapter
 * 5, figure 5-8 (the audio state diagram). Each test names what it checks. */
#include "core/rigel_context.h"
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

#define LINE 227u
#define AUD(channel, reg) (0x0a0u + (channel) * 16u + (reg))
#define LCH 0u
#define LCL 2u
#define LEN 4u
#define PER 6u
#define VOL 8u
#define DAT 10u
#define ON  0x8000u
#define INT_AUD0 0x0080u
#define MAX_FETCHES 4096

static rigel_u8 ram[0x80000];
static rigel_u32 fetches[MAX_FETCHES];
static unsigned fetch_count;
static RigelContext *ctx;
static unsigned step_size;
static int failures;

#define CHECK(condition) do { \
    if (!(condition)) { \
        printf("%s:%d (steps of %u): %s\n", __func__, __LINE__, step_size, #condition); \
        failures++; \
    } } while (0)

static rigel_u16 read16(void *opaque, rigel_u32 address)
{
    (void)opaque;
    if (fetch_count < MAX_FETCHES) {
        fetches[fetch_count++] = address;
    }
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

static void begin(void)
{
    rigel_config_t config = { 0 };

    config.chipset_model = RIGEL_CHIPSET_ECS;
    config.video_std = RIGEL_VIDEO_PAL;
    config.chip_ram_size = sizeof(ram);
    config.chip_ram.read16 = read16;
    config.chip_ram.write16 = write16;
    config.log_event_fn = quiet;            /* millions of trace events */
    memset(ram, 0, sizeof(ram));
    fetch_count = 0;
    ctx = rigel_create(&config);
}

static void end(void)
{
    rigel_destroy(ctx);
}

static void put(rigel_u32 reg, rigel_u16 value)
{
    rigel_custom_write16(ctx, reg, value);
}

static void run(unsigned cck)
{
    while (cck > 0) {
        unsigned n = cck < step_size ? cck : step_size;
        rigel_step(ctx, n);
        cck -= n;
    }
}

static void block(unsigned channel, rigel_u32 address, rigel_u16 words, rigel_u16 period)
{
    put(AUD(channel, LCH), (rigel_u16)(address >> 16));
    put(AUD(channel, LCL), (rigel_u16)address);
    put(AUD(channel, LEN), words);
    put(AUD(channel, PER), period);
    put(AUD(channel, VOL), 64);
}

static rigel_audio_channel_t *channel(unsigned n)
{
    return &ctx->chipset.paula.audio.ch[n];
}

static bool requested(rigel_u16 mask)
{
    return (rigel_custom_read16(ctx, 0x01eu) & mask) != 0;
}

static void acknowledge(rigel_u16 mask)
{
    put(0x09cu, mask);
}

/* 000 -> 001 -> 101 -> 010: the first word is discarded, the block starts at
 * AUDxLC and the interrupt comes with the discarded word. */
static void dma_starts_at_the_location(void)
{
    begin();
    ram[0x1000] = 0x11; ram[0x1001] = 0x22;
    block(0, 0x1000, 8, 400);
    put(0x096u, ON | 0x0201u);
    CHECK(channel(0)->state == RIGEL_AUDIO_DMA_FIRST);
    CHECK(!requested(INT_AUD0));
    run(LINE + 40);
    CHECK(fetch_count == 1);
    CHECK(requested(INT_AUD0));
    CHECK(rigel_get_audio_sample(ctx).left == 0);
    run(LINE);
    CHECK(fetch_count == 2 && fetches[1] == 0x1000);
    CHECK(channel(0)->current_sample == 0x11);
    run(400);
    CHECK(channel(0)->current_sample == 0x22);
    run(LINE);
    CHECK(fetches[2] == 0x1002);
    end();
}

/* lenfin: AUDxLC and AUDxLEN are taken again with the last word, and the
 * interrupt follows when that word starts. A block queued meanwhile plays next. */
static void blocks_follow_each_other(void)
{
    unsigned i, n = 0;
    rigel_u32 audio_fetches[16];

    begin();
    block(0, 0x1000, 2, 300);
    put(0x096u, ON | 0x0201u);
    run(LINE + 40);
    CHECK(requested(INT_AUD0));
    acknowledge(INT_AUD0);
    block(0, 0x2000, 3, 300);               /* what the handler queues */
    CHECK(!requested(INT_AUD0));
    while (!requested(INT_AUD0) && fetch_count < 10) {
        run(step_size);
    }
    CHECK(channel(0)->current_ptr >= 0x2000);
    run(6000);
    for (i = 1; i < fetch_count && n < 8; ++i) {
        audio_fetches[n++] = fetches[i];
    }
    CHECK(n == 8);
    CHECK(audio_fetches[0] == 0x1000 && audio_fetches[1] == 0x1002);
    CHECK(audio_fetches[2] == 0x2000 && audio_fetches[3] == 0x2002 && audio_fetches[4] == 0x2004);
    CHECK(audio_fetches[5] == 0x2000);
    end();
}

/* A 16 word block at period 200 interrupts every 6400 colour clocks. */
static void one_interrupt_for_each_block(void)
{
    unsigned count = 0, cck;

    begin();
    block(2, 0x1000, 16, 200);
    put(0x09au, 0xc000u | (INT_AUD0 << 2));
    put(0x096u, ON | 0x0204u);
    run(2 * LINE);
    acknowledge(INT_AUD0 << 2);
    for (cck = 0; cck < 64000; cck += 50) {
        run(50);
        if (requested(INT_AUD0 << 2)) {
            CHECK(rigel_get_ipl(ctx) == 4);
            count++;
            acknowledge(INT_AUD0 << 2);
        }
    }
    CHECK(count == 10);
    end();
}

/* A player turns DMA off, waits and starts another sample: it must begin at
 * its own start, with its own length. */
static void retrigger_starts_the_new_sample(void)
{
    unsigned before;

    begin();
    block(0, 0x1000, 1000, 300);
    put(0x096u, ON | 0x0201u);
    run(5000);
    put(0x096u, 0x0001u);
    run(1300);                              /* the word ends, then one more */
    CHECK(channel(0)->state == RIGEL_AUDIO_IDLE);
    block(0, 0x3000, 5, 300);
    before = fetch_count;
    acknowledge(INT_AUD0);
    put(0x096u, ON | 0x0001u);
    run(3 * LINE);
    CHECK(fetch_count >= before + 2 && fetches[before + 1] == 0x3000);
    CHECK(requested(INT_AUD0));
    end();
}

/* AUDxON is only looked at between words, so a shorter pulse goes unnoticed. */
static void short_pulse_is_missed(void)
{
    rigel_u32 pointer;

    begin();
    block(0, 0x1000, 1000, 2000);
    put(0x096u, ON | 0x0201u);
    run(3 * LINE);
    pointer = channel(0)->current_ptr;
    block(0, 0x3000, 5, 2000);
    put(0x096u, 0x0001u);
    run(100);
    put(0x096u, ON | 0x0001u);
    run(5000);
    CHECK(channel(0)->current_ptr >= pointer && channel(0)->current_ptr < 0x1100);
    end();
}

/* The master bit counts as much as the channel's. */
static void master_enable_gates_the_channel(void)
{
    begin();
    block(0, 0x1000, 8, 300);
    put(0x096u, ON | 0x0001u);
    run(3000);
    CHECK(fetch_count == 0 && channel(0)->state == RIGEL_AUDIO_IDLE);
    put(0x096u, ON | 0x0200u);
    run(3 * LINE);
    CHECK(fetch_count >= 2 && fetches[1] == 0x1000);
    end();
}

/* 000 -> 010: the processor's words. One interrupt for each; left without an
 * answer, the channel stops and holds its level. */
static void processor_feeds_the_channel(void)
{
    begin();
    put(AUD(1, PER), 500);
    put(AUD(1, VOL), 32);
    put(AUD(1, DAT), 0x4020u);
    CHECK(requested(INT_AUD0 << 1));
    CHECK(rigel_get_audio_sample(ctx).right == 0x40 * 32 * 2);
    CHECK(rigel_get_audio_sample(ctx).left == 0);
    acknowledge(INT_AUD0 << 1);
    run(500);
    CHECK(rigel_get_audio_sample(ctx).right == 0x20 * 32 * 2);
    put(AUD(1, DAT), 0xc0e0u);
    run(500);
    CHECK(requested(INT_AUD0 << 1));
    CHECK(rigel_get_audio_sample(ctx).right == -0x40 * 32 * 2);
    run(1000);                              /* never acknowledged */
    CHECK(channel(1)->state == RIGEL_AUDIO_IDLE);
    CHECK(rigel_get_audio_sample(ctx).right == -0x20 * 32 * 2);
    end();
}

/* A request already with Agnus is served after the channel is turned off, and
 * its word then plays as if the processor had written it. */
static void latched_request_survives_dmacon(void)
{
    begin();
    block(0, 0x1000, 8, 300);
    put(0x096u, ON | 0x0201u);
    put(0x096u, 0x0001u);
    CHECK(channel(0)->state == RIGEL_AUDIO_IDLE);
    run(LINE + 40);
    CHECK(fetch_count == 1);
    CHECK(channel(0)->state == RIGEL_AUDIO_OUT_HIGH || channel(0)->state == RIGEL_AUDIO_OUT_LOW);
    CHECK(requested(INT_AUD0));
    end();
}

/* 0 stands for 65536 in both counters; one word is a legal block. */
static void extreme_lengths_and_periods(void)
{
    begin();
    block(0, 0x1000, 0, 0);
    block(3, 0x2000, 1, 300);
    ram[0x2000] = 0x7f;
    put(0x096u, ON | 0x0209u);
    run(3 * LINE);
    CHECK(channel(0)->period_counter > 60000);
    CHECK(channel(0)->current_length > 60000);
    acknowledge(0x0780u);
    run(1500);
    CHECK(requested(INT_AUD0 << 3));
    CHECK(channel(3)->current_ptr == 0x2000 || channel(3)->current_ptr == 0x2002);
    end();
}

/* Attached channels write the next one's latches and are not heard. */
static void attached_channels_modulate(void)
{
    begin();
    put(0x09eu, ON | 0x0001u);              /* channel 0 -> volume of 1 */
    put(AUD(0, PER), 400);
    put(AUD(0, VOL), 64);
    put(AUD(1, VOL), 64);
    put(AUD(0, DAT), 0x0010u);
    CHECK(channel(1)->audvol == 0x10);
    CHECK(rigel_get_audio_sample(ctx).left == 0);
    end();

    begin();
    put(0x09eu, ON | 0x0040u);              /* channel 2 -> period of 3 */
    put(AUD(2, PER), 400);
    put(AUD(2, VOL), 64);
    put(AUD(2, DAT), 0x0123u);
    run(400);
    CHECK(channel(3)->audper == 0x0123);
    CHECK(rigel_get_audio_sample(ctx).right == 0);
    end();
}

/* Four channels at full volume: linear, and never clipped. */
static void mix_is_linear_at_full_scale(void)
{
    unsigned n;

    begin();
    for (n = 0; n < 4; ++n) {
        put(AUD(n, PER), 4000);
        put(AUD(n, VOL), 0x7fu);            /* bit 6 means 64 */
    }
    put(AUD(0, DAT), 0x7f00u);
    CHECK(rigel_get_audio_sample(ctx).left == 127 * 64 * 2);
    put(AUD(3, DAT), 0x7f00u);
    CHECK(rigel_get_audio_sample(ctx).left == 127 * 64 * 4);
    put(AUD(1, DAT), 0x8000u);
    put(AUD(2, DAT), 0x8000u);
    CHECK(rigel_get_audio_sample(ctx).right == -32768);
    end();
}

int main(void)
{
    static const unsigned sizes[] = { 1, 7, 50 };
    unsigned i;

    for (i = 0; i < 3; ++i) {
        step_size = sizes[i];
        dma_starts_at_the_location();
        blocks_follow_each_other();
        one_interrupt_for_each_block();
        retrigger_starts_the_new_sample();
        short_pulse_is_missed();
        master_enable_gates_the_channel();
        processor_feeds_the_channel();
        latched_request_survives_dmacon();
        extreme_lengths_and_periods();
        attached_channels_modulate();
        mix_is_linear_at_full_scale();
    }
    return failures != 0;
}
