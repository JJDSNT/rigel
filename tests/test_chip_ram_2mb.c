/* The Chip RAM an ECS Agnus reaches. With 2 MiB configured every DMA channel
 * must read or write above the first megabyte where its pointer says; with
 * less memory, or an OCS Agnus, the same pointers wrap as they always did.
 * Each channel has a 64 KiB bank of its own, so the banks the callbacks see
 * tell which channel went where. */
#include "core/rigel_context.h"
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

enum {
    MIB2 = 0x200000,
    BANK = 0x10000,
    BANKS = MIB2 / BANK,
    /* The bank of each channel, with 2 MiB. Modulo 1 MiB or 512 KiB they stay
     * apart from each other as well. */
    COPPER = 0x11,
    PLANE = 0x12,
    SPRITE = 0x13,
    BLIT_FROM = 0x14,
    BLIT_TO = 0x15,
    AUDIO = 0x16,
    DISK = 0x1f,
    BLT_WORDS = 16,
    DISK_WORDS = 64
};

struct chip_ram {
    rigel_u16 words[MIB2 / 2];
    unsigned reads[BANKS], writes[BANKS];
    unsigned outside;
};

static struct chip_ram ram;
static rigel_u8 adf[901120];
static int failures;

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct chip_ram *mem = opaque;

    if (addr >= MIB2) {
        mem->outside++;
        return 0u;
    }
    mem->reads[addr / BANK]++;
    return mem->words[addr / 2u];
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    struct chip_ram *mem = opaque;

    if (addr >= MIB2) {
        mem->outside++;
        return;
    }
    mem->writes[addr / BANK]++;
    mem->words[addr / 2u] = value;
}

static void quiet(const rigel_log_event_t *event, void *opaque)
{
    (void)event;
    (void)opaque;
}

static RigelContext *create(rigel_chipset_model_t model, rigel_u32 size)
{
    rigel_config_t cfg = { 0 };

    memset(&ram, 0, sizeof(ram));
    cfg.chipset_model = model;
    cfg.video_std = RIGEL_VIDEO_PAL;
    cfg.chip_ram_size = size;
    cfg.chip_ram.opaque = &ram;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    cfg.log_event_fn = quiet;
    return rigel_create(&cfg);
}

static void check(bool good, const char *setup, const char *what)
{
    if (!good) {
        printf("FAIL %s: %s\n", setup, what);
        failures++;
    }
}

/* Where one address of the DMA side arrives. */
static void check_wrap(const char *setup, rigel_chipset_model_t model, rigel_u32 size, rigel_u32 visible)
{
    static const rigel_u32 addresses[] = {
        0x000000u, 0x07fffeu, 0x080000u, 0x0ffffeu, 0x100000u, 0x123682u, 0x180000u, 0x1ffffeu, 0x200000u
    };
    RigelContext *ctx = create(model, size);
    unsigned i;

    if (ctx == NULL) {
        check(false, setup, "no context");
        return;
    }
    for (i = 0; i < sizeof(addresses) / sizeof(addresses[0]); ++i) {
        rigel_chip_ram_if_t mem = rigel_context_chip_ram(ctx);
        rigel_u32 expected = addresses[i] & (visible - 1u);

        memset(&ram, 0, sizeof(ram));
        mem.write16(mem.opaque, addresses[i], 0x5aa5u);
        if (ram.words[expected / 2u] != 0x5aa5u || ram.outside != 0u ||
            mem.read16(mem.opaque, addresses[i]) != 0x5aa5u) {
            printf("FAIL %s: $%06x does not arrive at $%06x\n", setup, (unsigned)addresses[i], (unsigned)expected);
            failures++;
        }
    }
    rigel_destroy(ctx);
}

static void pointer(RigelContext *ctx, rigel_u32 reg, rigel_u32 addr)
{
    rigel_custom_write16(ctx, reg, (rigel_u16)(addr >> 16));
    rigel_custom_write16(ctx, reg + 2u, (rigel_u16)addr);
}

/* All channels at once for two frames, and then which banks they used. */
static void check_channels(const char *setup, rigel_chipset_model_t model, rigel_u32 size, unsigned visible_banks)
{
    static const struct { unsigned bank; bool writes; const char *name; } channels[] = {
        { COPPER, false, "the copper" },
        { PLANE, false, "the bitplane" },
        { SPRITE, false, "the sprite" },
        { BLIT_FROM, false, "the blitter's source" },
        { BLIT_TO, true, "the blitter's destination" },
        { AUDIO, false, "the audio channel" },
        { DISK, true, "the disk" },
    };
    RigelContext *ctx = create(model, size);
    rigel_u32 copper_list = (rigel_u32)COPPER * BANK + 0x682u;
    rigel_u32 mask = (rigel_u32)visible_banks * BANK - 1u;
    /* One read belongs to no bank: the word Paula asks for when the audio DMA
     * starts and throws away, before it has loaded the pointer. */
    unsigned expected_reads = 1, expected_writes = 0, reads = 0, writes = 0;
    rigel_beam_geometry_t beam;
    unsigned i;

    if (ctx == NULL || rigel_floppy_insert(ctx, RIGEL_FLOPPY_DRIVE_DF0, adf, sizeof(adf)) != RIGEL_STATUS_OK) {
        check(false, setup, "no context or no disk");
        rigel_destroy(ctx);
        return;
    }
    beam = rigel_get_beam_geometry(ctx);

    /* COLOR00 = $0a5f, and the end of the list. */
    ram.words[((copper_list) & mask) / 2u] = RIGEL_REG_COLOR00;
    ram.words[((copper_list + 2u) & mask) / 2u] = 0x0a5fu;
    ram.words[((copper_list + 4u) & mask) / 2u] = 0xffffu;
    ram.words[((copper_list + 6u) & mask) / 2u] = 0xfffeu;
    for (i = 0; i < BLT_WORDS; ++i)
        ram.words[((((rigel_u32)BLIT_FROM * BANK) & mask) / 2u) + i] = (rigel_u16)(0x1100u + i);

    pointer(ctx, RIGEL_REG_COP1LCH, copper_list);
    rigel_custom_write16(ctx, RIGEL_REG_COPJMP1, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2c81u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTRT, 0x0038u);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTOP, 0x00d0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPLCON0, 0x1200u);
    pointer(ctx, RIGEL_REG_BPL1PTH, (rigel_u32)PLANE * BANK);
    for (i = 0; i < 8u; ++i)
        pointer(ctx, 0x120u + i * 4u, (rigel_u32)SPRITE * BANK + i * 0x100u);
    pointer(ctx, RIGEL_REG_AUD0LCH, (rigel_u32)AUDIO * BANK);
    rigel_custom_write16(ctx, RIGEL_REG_AUD0LEN, 32u);
    rigel_custom_write16(ctx, RIGEL_REG_AUD0PER, 200u);

    rigel_cia_write(ctx, 1u, 3u, 0xffu);
    rigel_cia_write(ctx, 1u, 1u, 0x7fu);
    rigel_cia_write(ctx, 1u, 1u, 0x77u);    /* DF0 with its motor on */
    pointer(ctx, RIGEL_REG_DSKPTH, (rigel_u32)DISK * BANK);

    rigel_custom_write16(ctx, RIGEL_REG_DMACON,
        RIGEL_SETCLR | RIGEL_DMACON_DMAEN | RIGEL_DMACON_BPLEN | RIGEL_DMACON_COPEN |
        RIGEL_DMACON_BLTEN | 0x0020u /* SPREN */ | 0x0010u /* DSKEN */ | 0x0001u /* AUD0EN */);
    rigel_custom_write16(ctx, RIGEL_REG_DSKLEN, 0x8000u | DISK_WORDS);
    rigel_custom_write16(ctx, RIGEL_REG_DSKLEN, 0x8000u | DISK_WORDS);

    /* A to D, one line */
    rigel_custom_write16(ctx, 0x040u, 0x09f0u);
    rigel_custom_write16(ctx, 0x042u, 0u);
    rigel_custom_write16(ctx, 0x044u, 0xffffu);
    rigel_custom_write16(ctx, 0x046u, 0xffffu);
    pointer(ctx, 0x050u, (rigel_u32)BLIT_FROM * BANK);
    pointer(ctx, 0x054u, (rigel_u32)BLIT_TO * BANK);
    rigel_custom_write16(ctx, 0x058u, (rigel_u16)(1u << 6 | BLT_WORDS));

    for (i = 0; i < 2u * 313u; ++i)
        rigel_step(ctx, beam.line_clocks);

    for (i = 0; i < sizeof(channels) / sizeof(channels[0]); ++i) {
        unsigned bank = channels[i].bank % visible_banks;
        unsigned count = channels[i].writes ? ram.writes[bank] : ram.reads[bank];

        if (count == 0u) {
            printf("FAIL %s: %s does not use bank $%02x\n", setup, channels[i].name, bank);
            failures++;
        }
        if (channels[i].writes)
            expected_writes += count;
        else
            expected_reads += count;
    }
    for (i = 0; i < BANKS; ++i) {
        reads += ram.reads[i];
        writes += ram.writes[i];
    }
    if (reads != expected_reads || writes != expected_writes || ram.outside != 0u) {
        printf("FAIL %s: %u reads and %u writes outside the channels' banks\n", setup,
               reads - expected_reads + ram.outside, writes - expected_writes);
        failures++;
    }
    check(rigel_custom_read16(ctx, RIGEL_REG_COLOR00) == 0x0a5fu, setup, "the copper list did not run");
    for (i = 0; i < BLT_WORDS; ++i) {
        if (ram.words[((((rigel_u32)BLIT_TO * BANK) & mask) / 2u) + i] != 0x1100u + i) {
            check(false, setup, "the blit did not arrive");
            break;
        }
    }
    rigel_destroy(ctx);
}

int main(void)
{
    check_wrap("OCS, 512 KiB", RIGEL_CHIPSET_OCS, 0x80000u, 0x80000u);
    check_wrap("OCS, 2 MiB", RIGEL_CHIPSET_OCS, 0x200000u, 0x80000u);
    check_wrap("ECS, no size", RIGEL_CHIPSET_ECS, 0u, 0x100000u);
    check_wrap("ECS, 512 KiB", RIGEL_CHIPSET_ECS, 0x80000u, 0x80000u);
    check_wrap("ECS, 1 MiB", RIGEL_CHIPSET_ECS, 0x100000u, 0x100000u);
    check_wrap("ECS, 2 MiB", RIGEL_CHIPSET_ECS, 0x200000u, 0x200000u);

    check_channels("channels, OCS, 2 MiB", RIGEL_CHIPSET_OCS, 0x200000u, 8u);
    check_channels("channels, ECS, 1 MiB", RIGEL_CHIPSET_ECS, 0x100000u, 16u);
    check_channels("channels, ECS, 2 MiB", RIGEL_CHIPSET_ECS, 0x200000u, 32u);

    if (failures == 0)
        printf("PASS\n");
    return failures != 0;
}
