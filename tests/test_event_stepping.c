/* A host may let the CPU run ahead of the chipset and step only when something the CPU
 * can notice may have happened: rigel_cpu_must_follow() and
 * rigel_get_next_observable_deadline(). This runs the same random program on three
 * machines and demands that it cannot tell them apart:
 *
 *   clocks        one colour clock at a time, the finest there is
 *   instructions  after each instruction, and at each deadline within it
 *   events        the way described in docs/timing_model.md
 *
 * The program branches on what it reads, so a single difference spreads. */
#include "rigel/rigel.h"
#include "rigel/rigel_audio.h"
#include "rigel/rigel_floppy.h"
#include "rigel/rigel_keyboard.h"
#include "rigel/rigel_mmio.h"
#include "rigel/rigel_serial.h"
#include "rigel/rigel_time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum mode { CLOCKS, INSTRUCTIONS, EVENTS, MODES };
static const char *const mode_names[] = {"clocks", "instructions", "events"};

struct variant {
    const char *name;
    rigel_chipset_model_t model;
    rigel_video_std_t video;
    rigel_u32 ram_size;
    bool exact;
    unsigned shortest, longest;     /* colour clocks an instruction takes */
};
static const struct variant variants[] = {
    {"ECS PAL 1 MB, 68000", RIGEL_CHIPSET_ECS, RIGEL_VIDEO_PAL, 0x100000u, false, 2, 12},
    {"ECS PAL 1 MB, fast CPU", RIGEL_CHIPSET_ECS, RIGEL_VIDEO_PAL, 0x100000u, false, 0, 2},
    {"OCS PAL 512 KB, 68000", RIGEL_CHIPSET_OCS, RIGEL_VIDEO_PAL, 0x80000u, false, 2, 12},
    {"OCS NTSC 512 KB, long instructions", RIGEL_CHIPSET_OCS, RIGEL_VIDEO_NTSC, 0x80000u, false, 2, 79},
    {"ECS PAL 512 KB, cycle exact", RIGEL_CHIPSET_ECS, RIGEL_VIDEO_PAL, 0x80000u, true, 2, 12},
    {"ECS NTSC 1 MB, cycle exact, fast CPU", RIGEL_CHIPSET_ECS, RIGEL_VIDEO_NTSC, 0x100000u, true, 0, 3},
};

struct machine {
    RigelContext *rigel;
    enum mode mode;
    rigel_u8 *ram;
    rigel_u32 ram_size;
    rigel_cycle_t time, next;       /* the CPU's; the chipset's next event */
    bool follow, frame_ready;
    rigel_u8 ipl;                   /* as the CPU knows it */
    rigel_u64 random, seen, pictures, sound, serial;
    struct { rigel_cycle_t time; rigel_u32 address, value; char kind; } last[32];   /* for the report */
    rigel_u32 noted;
    rigel_u64 sound_count, frames, interrupts, steps, instructions;
};

static rigel_u8 disk_image[901120];

static void ignore_event(const rigel_log_event_t *event, void *opaque) { (void)event; (void)opaque; }

static rigel_u16 ram_read(void *opaque, rigel_u32 address)
{
    struct machine *m = opaque;
    address &= m->ram_size - 2u;
    return (rigel_u16)(m->ram[address] << 8 | m->ram[address + 1u]);
}

static void ram_write(void *opaque, rigel_u32 address, rigel_u16 value)
{
    struct machine *m = opaque;
    address &= m->ram_size - 2u;
    m->ram[address] = (rigel_u8)(value >> 8);
    m->ram[address + 1u] = (rigel_u8)value;
}

static rigel_u64 mix(rigel_u64 hash, rigel_u64 value) { return (hash ^ value) * 1099511628211ull ^ value >> 32; }

static void note(struct machine *m, char kind, rigel_u32 address, rigel_u32 value)
{
    m->last[m->noted % 32u].time = m->time;
    m->last[m->noted % 32u].address = address;
    m->last[m->noted % 32u].value = value;
    m->last[m->noted++ % 32u].kind = kind;
}

/* ---- The three ways of keeping the chipset in step ---- */

static void take_state(struct machine *m)
{
    if (m->ipl != rigel_get_ipl(m->rigel))
        note(m, 'I', (rigel_u32)rigel_get_time(m->rigel), rigel_get_ipl(m->rigel));
    m->ipl = rigel_get_ipl(m->rigel);
    if (m->mode == EVENTS) {
        m->follow = rigel_cpu_must_follow(m->rigel);
        m->next = rigel_get_next_observable_deadline(m->rigel);
    } else if (m->mode == INSTRUCTIONS) {
        m->next = rigel_get_next_deadline(m->rigel);
    }
}

static void output(struct machine *m)
{
    static rigel_i16 samples[2 * 8192];
    rigel_serial_word_t words[64];
    rigel_frame_t frame;
    rigel_u32 count, i;

    if (rigel_get_frame(m->rigel, &frame) && frame.pixels != NULL) {
        for (i = 0; i < frame.height; ++i) {
            const rigel_u8 *row = (const rigel_u8 *)frame.pixels + (size_t)i * frame.pitch;
            rigel_u32 x, pixel;
            for (x = 0; x < frame.width; ++x) {
                memcpy(&pixel, row + x * 4u, 4u);
                m->pictures = mix(m->pictures, pixel);
            }
        }
    }
    count = rigel_audio_read(m->rigel, samples, 8192u);
    for (i = 0; i < count * 2u; ++i)
        m->sound = mix(m->sound, (rigel_u16)samples[i]);
    m->sound_count += count;
    while ((count = rigel_serial_read_tx(m->rigel, words, 64u)) != 0u)
        for (i = 0; i < count; ++i)
            m->serial = mix(mix(m->serial, words[i].time), words[i].word);
    m->frames++;
}

static void step(struct machine *m, rigel_cycle_t target)
{
    rigel_step_result_t result = rigel_step_until(m->rigel, target);

    m->steps++;
    if (result.events & RIGEL_EVENT_FRAME_READY)
        output(m);
    take_state(m);
}

/* To the CPU's time, stopping at each deadline on the way. */
static void catch_up(struct machine *m)
{
    rigel_cycle_t now;

    while ((now = rigel_get_time(m->rigel)) < m->time) {
        rigel_cycle_t target = m->mode == CLOCKS ? now + 1u : m->next;
        step(m, target <= now || target > m->time ? m->time : target);
    }
}

static void after_instruction(struct machine *m)
{
    if (m->mode != EVENTS || m->follow || m->time >= m->next)
        catch_up(m);
}

/* ---- What the program does ---- */

static rigel_u32 dice(struct machine *m, rigel_u32 sides)
{
    m->random = m->random * 6364136223846793005ull + 1442695040888963407ull;
    return (rigel_u32)((m->random >> 33) % sides);
}

static rigel_u16 cpu_read(struct machine *m, rigel_u32 address, unsigned size)
{
    rigel_u32 value = 0;

    if (address < m->ram_size) {            /* the event host does not step for this */
        note(m, 'r', address, ram_read(m, address));
        return ram_read(m, address);
    }
    catch_up(m);
    (void)rigel_mmio_read(m->rigel, address, (rigel_u8)size, &value);
    note(m, 'R', address, value);
    take_state(m);
    return (rigel_u16)value;
}

static void cpu_write(struct machine *m, rigel_u32 address, unsigned size, rigel_u32 value)
{
    note(m, 'W', address, value);
    catch_up(m);                            /* DMA must read the old value until now */
    if (address < m->ram_size) {
        ram_write(m, address, (rigel_u16)value);
        return;
    }
    (void)rigel_mmio_write(m->rigel, address, (rigel_u8)size, value);
    take_state(m);
}

static void custom(struct machine *m, rigel_u32 reg, rigel_u32 value) { cpu_write(m, 0xdff000u + reg, 2u, value & 0xffffu); }
static void cia(struct machine *m, unsigned chip, rigel_u32 reg, rigel_u32 value)
{
    cpu_write(m, (chip ? 0xbfd000u : 0xbfe001u) + (reg << 8), 1u, value & 0xffu);
}

enum { LISTS = 0x1000, WORK = 0x4000, WORK_SIZE = 0x8000 };

/* One word of a Copper list, or of a pair that makes sense. */
static void copper_instruction(struct machine *m, rigel_u32 address)
{
    static const rigel_u16 registers[] = {0x180, 0x182, 0x184, 0x09c, 0x09c, 0x096, 0x100, 0x102, 0x108, 0x0aa,
        0x0a8, 0x0a6, 0x0e0, 0x0e2, 0x120, 0x122, 0x088, 0x08a, 0x058, 0x040, 0x042, 0x054, 0x056, 0x050, 0x052, 0x030, 0x092, 0x08e};
    rigel_u16 first, second = (rigel_u16)dice(m, 0x10000u);

    switch (dice(m, 8u)) {
    case 0: case 1: case 2:                 /* WAIT, also below line 255 and with partial masks */
        first = (rigel_u16)(dice(m, 256u) << 8 | dice(m, 114u) << 1 | 1u);
        second = dice(m, 3u) ? 0xfffeu : (rigel_u16)((dice(m, 256u) << 8 | dice(m, 128u) << 1) & 0xfffeu);
        break;
    case 3:                                 /* SKIP */
        first = (rigel_u16)(dice(m, 256u) << 8 | dice(m, 114u) << 1 | 1u);
        second = 0xffffu;
        break;
    default:
        first = registers[dice(m, sizeof(registers) / sizeof(registers[0]))];
        if (first == 0x09cu)
            second = (rigel_u16)(0x8000u | 1u << dice(m, 14u));
        else if (first == 0x096u)
            second = (rigel_u16)((second & 0x056fu) | (dice(m, 2u) ? 0x8000u : 0u));
        else if (first == 0x058u)
            second = (rigel_u16)(dice(m, 24u) << 6 | dice(m, 12u));
        else if (first == 0x050u || first == 0x054u || first == 0x0e0u)
            second = 0;
        else if (first == 0x052u || first == 0x056u || first == 0x0e2u)
            second = (rigel_u16)(WORK + (second & 0x3ffeu));
    }
    cpu_write(m, address, 2u, first);
    cpu_write(m, address + 2u, 2u, second);
}

static void change_something(struct machine *m)
{
    rigel_u32 value = dice(m, 0x10000u), channel = dice(m, 4u) * 0x10u;
    unsigned chip = (unsigned)dice(m, 2u);

    switch (dice(m, 24u)) {
    case 0: custom(m, 0x096u, 0x8200u | (value & 0x05efu)); break;
    case 1: custom(m, 0x096u, value & 0x05efu); break;
    case 2: custom(m, 0x09au, 0xc000u | value); break;
    case 3: custom(m, 0x09au, value & 0x3fffu & ~(1u << dice(m, 14u))); break;
    case 4: custom(m, 0x09cu, value & 0x7fffu); break;
    case 5: custom(m, 0x09cu, 0x8000u | 1u << dice(m, 14u)); break;
    case 6:                                 /* a blit, sometimes over the Copper's list */
        custom(m, 0x040u, 0x0900u | (value & 0xf6ffu));
        custom(m, 0x042u, dice(m, 4u) ? 0u : value & 0x00ffu);
        custom(m, 0x044u, value);
        custom(m, 0x050u, 0u); custom(m, 0x052u, WORK + (dice(m, WORK_SIZE) & ~1u));
        custom(m, 0x054u, 0u); custom(m, 0x056u, dice(m, 12u) ? WORK + (dice(m, WORK_SIZE) & ~1u) : LISTS);
        custom(m, 0x058u, (1u + dice(m, 20u)) << 6 | dice(m, 24u));
        break;
    case 7:                                 /* move or restart the Copper */
        custom(m, 0x080u, 0u);
        custom(m, 0x082u, LISTS + (dice(m, 0x400u) & ~3u));
        if (dice(m, 2u))
            custom(m, 0x088u, 0u);
        break;
    case 8: custom(m, 0x02eu, value & 2u); break;
    case 9: case 10:                        /* sound */
        custom(m, 0x0a0u + channel, 0u);
        custom(m, 0x0a2u + channel, WORK + (value & 0x3ffeu));
        custom(m, 0x0a4u + channel, 1u + dice(m, 40u));
        custom(m, 0x0a6u + channel, dice(m, 4u) ? 124u + dice(m, 900u) : dice(m, 130u));
        custom(m, 0x0a8u + channel, dice(m, 70u));
        break;
    case 11: custom(m, 0x0aau + channel, value); break;
    case 12: custom(m, 0x09eu, (value & 0x80ffu)); break;
    case 13: custom(m, 0x100u, (value & 0xe07cu) | 0x0200u); break;
    case 14: custom(m, 0x092u, 0x38u + (value & 0x18u)); custom(m, 0x094u, 0xd0u); custom(m, 0x08eu, 0x2c81u); custom(m, 0x090u, 0x2cc1u); break;
    case 15:                                /* a timer, sometimes very short */
        cia(m, chip, 4u, value); cia(m, chip, 5u, dice(m, 3u) ? dice(m, 8u) : 0u);
        cia(m, chip, 0xeu, 0x01u | (value & 0x18u));
        break;
    case 16:                                /* timer B, sometimes counting A's underflows */
        cia(m, chip, 6u, value); cia(m, chip, 7u, dice(m, 3u) ? dice(m, 4u) : 0u);
        cia(m, chip, 0xfu, 0x01u | (value & 0x58u));
        break;
    case 17: cia(m, chip, 0xdu, dice(m, 4u) ? 0x80u | (value & 0x1fu) : value & 0x1fu); break;
    case 18: cia(m, chip, dice(m, 2u) ? 0xeu : 0xfu, value & 0x18u); break;     /* stop a scheduled one */
    case 19:                                /* the alarm */
        cia(m, chip, 0xfu, 0x80u); cia(m, chip, 0xau, 0u); cia(m, chip, 9u, 0u); cia(m, chip, 8u, value); cia(m, chip, 0xfu, 0u);
        break;
    case 20: custom(m, 0x032u, 20u + dice(m, 200u)); break;
    case 21: custom(m, 0x030u, 0x100u | (value & 0xffu)); break;
    case 22:                                /* acknowledge the keyboard */
        cia(m, 0, 0xeu, 0x40u); cia(m, 0, 0xeu, 0u);
        break;
    default:                                /* the disk */
        if (dice(m, 6u) == 0u) {
            cia(m, 1, 1u, 0xffu); cia(m, 1, 1u, 0x7fu); cia(m, 1, 1u, 0x77u);
            custom(m, 0x020u, 0u); custom(m, 0x022u, WORK + (value & 0x3ffeu));
            custom(m, 0x096u, 0x8210u); custom(m, 0x07eu, 0x4489u);
            custom(m, 0x024u, 0x8000u | dice(m, 600u)); custom(m, 0x024u, 0x8000u | dice(m, 600u));
        } else {
            custom(m, 0x024u, 0x4000u);
        }
        break;
    }
}

static void instruction(struct machine *m, const struct variant *variant)
{
    static const rigel_u16 readable[] = {0x01e, 0x01c, 0x002, 0x004, 0x006, 0x00e, 0x010, 0x018, 0x01a, 0x016, 0x012};
    rigel_u32 what = dice(m, 1000u);

    if (what < 60u) {
        m->seen = mix(m->seen, cpu_read(m, WORK + (dice(m, WORK_SIZE) & ~1u), 2u));
    } else if (what < 90u) {
        cpu_write(m, WORK + (dice(m, WORK_SIZE) & ~1u), 2u, dice(m, 0x10000u));
    } else if (what < 110u) {
        copper_instruction(m, LISTS + (dice(m, 0x400u) & ~3u));
    } else if (what < 140u) {
        m->seen = mix(m->seen, cpu_read(m, 0xdff000u + readable[dice(m, sizeof(readable) / sizeof(readable[0]))], 2u));
    } else if (what < 150u) {
        m->seen = mix(m->seen, cpu_read(m, (dice(m, 2u) ? 0xbfd000u : 0xbfe001u) + (dice(m, 16u) << 8), 1u));
    } else if (what < 160u) {
        change_something(m);
    } else if (what < 161u) {
        catch_up(m);                        /* input comes from the host, between instructions */
        if (dice(m, 2u))
            (void)rigel_keyboard_inject(m->rigel, (rigel_u8)dice(m, 0x60u), dice(m, 2u) != 0u);
        else {
            rigel_u16 word = (rigel_u16)dice(m, 256u);
            (void)rigel_serial_write_rx(m->rigel, &word, 1u);
        }
        take_state(m);
    }
    m->time += variant->shortest + dice(m, variant->longest - variant->shortest + 1u);
    after_instruction(m);
    m->instructions++;
    /* Interrupts: seen between instructions, and answered. */
    if (m->ipl != 0u) {
        m->interrupts++;
        m->seen = mix(m->seen, (rigel_u64)m->ipl << 32 | m->instructions);
        m->random ^= m->instructions;
        if (dice(m, 4u) == 0u) {
            if (m->ipl == 2u || m->ipl == 6u)
                (void)cpu_read(m, m->ipl == 2u ? 0xbfed01u : 0xbfdd00u, 1u);
            custom(m, 0x09cu, dice(m, 8u) ? cpu_read(m, 0xdff01eu, 2u) & 0x3fffu : 0x3fffu);
        }
    }
}

static bool start(struct machine *m, enum mode mode, const struct variant *variant, rigel_u32 seed)
{
    rigel_config_t config;
    rigel_u32 i;

    memset(m, 0, sizeof(*m));
    m->mode = mode;
    m->random = seed * 2654435761u + 1u;
    m->ram_size = variant->ram_size;
    m->ram = calloc(1, m->ram_size);
    memset(&config, 0, sizeof(config));
    config.chipset_model = variant->model;
    config.video_std = variant->video;
    config.cycle_exact = variant->exact;
    config.chip_ram_size = variant->ram_size;
    config.chip_ram.opaque = m;
    config.chip_ram.read16 = ram_read;
    config.chip_ram.write16 = ram_write;
    config.log_event_fn = ignore_event;
    m->rigel = rigel_create(&config);
    if (m->ram == NULL || m->rigel == NULL || !rigel_audio_set_rate(m->rigel, 44100u) ||
        rigel_floppy_insert(m->rigel, RIGEL_FLOPPY_DRIVE_DF0, disk_image, sizeof(disk_image)) != RIGEL_STATUS_OK)
        return false;
    take_state(m);
    cia(m, 0, 2u, 3u); cia(m, 0, 0u, 0u);
    cia(m, 1, 3u, 0xffu);
    for (i = 0; i < 0x400u; i += 4u)
        copper_instruction(m, LISTS + i);
    custom(m, 0x080u, 0u); custom(m, 0x082u, LISTS); custom(m, 0x088u, 0u);
    custom(m, 0x096u, 0x83efu); custom(m, 0x09au, 0xffffu);
    return true;
}

static void finish(struct machine *m)
{
    rigel_destroy(m->rigel);
    free(m->ram);
}

/* Everything the program and its user could have noticed so far. */
static const char *difference(const struct machine *a, const struct machine *b)
{
    if (a->time != b->time || a->random != b->random || a->seen != b->seen) return "what the CPU saw";
    if (a->ipl != b->ipl) return "the interrupt level";
    if (a->pictures != b->pictures || a->frames != b->frames) return "the pictures";
    if (a->sound != b->sound || a->sound_count != b->sound_count) return "the sound";
    if (a->serial != b->serial) return "the serial port";
    return NULL;
}

static void report(const struct machine *a, const struct machine *b)
{
    unsigned i;
    for (i = 0; i < 32u; ++i) {
        printf("  %8llu %c %06x %04x   |   %8llu %c %06x %04x\n",
            (unsigned long long)a->last[(a->noted + i) % 32u].time, a->last[(a->noted + i) % 32u].kind,
            (unsigned)a->last[(a->noted + i) % 32u].address, (unsigned)a->last[(a->noted + i) % 32u].value,
            (unsigned long long)b->last[(b->noted + i) % 32u].time, b->last[(b->noted + i) % 32u].kind,
            (unsigned)b->last[(b->noted + i) % 32u].address, (unsigned)b->last[(b->noted + i) % 32u].value);
    }
}

int main(int argc, char **argv)
{
    unsigned programs = argc > 1 ? (unsigned)atoi(argv[1]) : 6u;
    rigel_cycle_t length = argc > 2 ? (rigel_cycle_t)atoi(argv[2]) * 71051u : 4u * 71051u;
    unsigned first = argc > 3 ? (unsigned)atoi(argv[3]) : 1u;
    unsigned v, seed, mode;
    int failures = 0;

    for (v = 0; v < sizeof(disk_image); ++v)
        disk_image[v] = (rigel_u8)(v * 7u ^ v >> 9);
    for (v = argc > 4 ? (unsigned)atoi(argv[4]) : 0u; v < sizeof(variants) / sizeof(variants[0]); ++v) {
        rigel_u64 steps[MODES] = {0}, interrupts = 0, instructions = 0;
        for (seed = first; seed < first + programs; ++seed) {
            struct machine m[MODES];
            const char *different = NULL;
            for (mode = 0; mode < MODES; ++mode)
                if (!start(&m[mode], (enum mode)mode, &variants[v], seed + v * 1000u))
                    return 1;
            while (different == NULL && m[0].time < length) {
                for (mode = 0; mode < MODES; ++mode)
                    instruction(&m[mode], &variants[v]);
                for (mode = 1; mode < MODES && different == NULL; ++mode)
                    if ((different = difference(&m[0], &m[mode])) != NULL) {
                        printf("%s, program %u: with %s, %s differs after instruction %llu, clock %llu\n",
                            variants[v].name, seed, mode_names[mode], different,
                            (unsigned long long)m[0].instructions, (unsigned long long)m[0].time);
                        if (programs == 1u)
                            report(&m[0], &m[mode]);
                    }
            }
            for (mode = 0; mode < MODES; ++mode)
                catch_up(&m[mode]);
            for (mode = 1; mode < MODES && different == NULL; ++mode)
                if (memcmp(m[0].ram, m[mode].ram, m[0].ram_size) != 0) {
                    different = "Chip RAM";
                    printf("%s, program %u: with %s, Chip RAM differs at the end\n", variants[v].name, seed, mode_names[mode]);
                }
            failures += different != NULL;
            interrupts += m[0].interrupts;
            instructions += m[0].instructions;
            for (mode = 0; mode < MODES; ++mode) {
                steps[mode] += m[mode].steps;
                finish(&m[mode]);
            }
        }
        printf("%-38s %9llu instructions, %7llu with an interrupt; steps %llu, %llu, %llu\n", variants[v].name,
            (unsigned long long)instructions, (unsigned long long)interrupts, (unsigned long long)steps[CLOCKS],
            (unsigned long long)steps[INSTRUCTIONS], (unsigned long long)steps[EVENTS]);
    }
    if (failures != 0)
        printf("%d programs could tell the ways of stepping apart\n", failures);
    return failures != 0;
}
