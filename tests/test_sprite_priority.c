/* Sprites before and behind playfields in a finished picture: Hardware Reference Manual,
 * "Setting the Priority Control Register", table 7-2 and its example. */
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

enum {
    SPRITES = 0x2000, FULL = 0x4000, EMPTY = 0x5000, LINE = 100,
    BACK = 0x000, PF1 = 0x00f, PF2 = 0x0f0, SPRITE = 0xf00
};
static rigel_u16 ram[0x8000];
static int failures;

static rigel_u16 read16(void *opaque, rigel_u32 at) { (void)opaque; return ram[(at >> 1) & 0x7fffu]; }
static void write16(void *opaque, rigel_u32 at, rigel_u16 value) { (void)opaque; ram[(at >> 1) & 0x7fffu] = value; }

/* What is seen in the middle of each sprite, which covers a playfield, or two. */
static void look(int dual, rigel_u16 bplcon2, rigel_u32 seen[8])
{
    rigel_config_t config = {0};
    rigel_frame_t frame;
    RigelContext *ctx;

    config.video_std = RIGEL_VIDEO_PAL;
    config.chip_ram_size = sizeof(ram);
    config.chip_ram.read16 = read16;
    config.chip_ram.write16 = write16;
    ctx = rigel_create(&config);
    rigel_custom_write16(ctx, 0x08e, 0x2c81);
    rigel_custom_write16(ctx, 0x090, 0x2cc1);
    rigel_custom_write16(ctx, 0x092, 0x0038);
    rigel_custom_write16(ctx, 0x094, 0x00d0);
    rigel_custom_write16(ctx, 0x100, dual ? 0x2600 : 0x1200);
    rigel_custom_write16(ctx, 0x104, bplcon2);
    rigel_custom_write16(ctx, 0x108, 0xffd8);           /* the same line again and again */
    rigel_custom_write16(ctx, 0x10a, 0xffd8);
    rigel_custom_write16(ctx, 0x0e0, 0);
    rigel_custom_write16(ctx, 0x0e2, FULL);
    rigel_custom_write16(ctx, 0x0e4, 0);
    rigel_custom_write16(ctx, 0x0e6, FULL);
    rigel_custom_write16(ctx, 0x180, BACK);
    rigel_custom_write16(ctx, 0x182, PF1);
    rigel_custom_write16(ctx, 0x192, PF2);
    for (unsigned i = 0; i < 8; i++) {
        rigel_custom_write16(ctx, (rigel_u16)(0x1a2 + i / 2 * 8), SPRITE);
        rigel_custom_write16(ctx, (rigel_u16)(0x120 + 4 * i), 0);
        rigel_custom_write16(ctx, (rigel_u16)(0x122 + 4 * i), (rigel_u16)(SPRITES + i * 0x100));
    }
    rigel_custom_write16(ctx, 0x096, 0x8320);           /* bitplanes and sprites */
    for (int frames = 0; frames < 2;)
        frames += (rigel_step(ctx, 227).events & RIGEL_EVENT_FRAME_READY) != 0;
    memset(seen, 0, 8 * sizeof(seen[0]));
    if (rigel_get_frame(ctx, &frame))
        for (unsigned i = 0; i < 8; i++) {
            const rigel_u32 *row = (const rigel_u32 *)((const char *)frame.pixels + (LINE - 44 + 8) * frame.pitch);
            seen[i] = row[frame.width - 320 + i * 40 + 8] & 0xffffffu;
        }
    rigel_destroy(ctx);
}

static rigel_u32 rgb(unsigned colour)
{
    return (colour >> 8 & 15) * 0x110000u | (colour >> 4 & 15) * 0x1100u | (colour & 15) * 0x11u;
}

static void expect(const char *what, int dual, rigel_u16 bplcon2, unsigned pairs_before, unsigned playfield)
{
    rigel_u32 seen[8];

    look(dual, bplcon2, seen);
    for (unsigned i = 0; i < 8; i++) {
        rigel_u32 want = rgb(i / 2 < pairs_before ? SPRITE : playfield);
        if (seen[i] != want) {
            printf("FAIL %s, BPLCON2 %03x, sprite %u: %06x instead of %06x\n", what, (unsigned)bplcon2, i,
                (unsigned)seen[i], (unsigned)want);
            failures++;
        }
    }
}

int main(void)
{
    for (unsigned i = 0; i < 8; i++) {                  /* lines LINE to LINE + 16 */
        rigel_u16 *at = &ram[(SPRITES + i * 0x100) / 2];
        unsigned left = 0x81 + i * 40;
        *at++ = (rigel_u16)(LINE << 8 | left >> 1);
        *at++ = (rigel_u16)((LINE + 16) << 8 | (left & 1));
        for (unsigned line = 0; line < 16; line++, at += 2)
            *at = 0xffff;
    }
    for (unsigned i = 0; i < 24; i++)
        ram[FULL / 2 + i] = 0xffff;
    for (unsigned value = 0; value <= 4; value++) {
        /* The other playfield's bits say the opposite, to show whose are obeyed. */
        expect("one playfield", 0, (rigel_u16)(value << 3 | (4 - value)), value, PF1);
        expect("playfield 1 in front", 1, (rigel_u16)((4 - value) << 3 | value), value, PF1);
        expect("playfield 2 in front", 1, (rigel_u16)(0x40 | value << 3 | (4 - value)), value, PF2);
    }
    puts(failures ? "test_sprite_priority: FAIL" : "test_sprite_priority: PASS");
    return failures != 0;
}
