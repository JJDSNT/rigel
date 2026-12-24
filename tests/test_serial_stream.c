#include "chipset/paula/serial.h"
#include "rigel/rigel.h"

#include <stdio.h>

/* 31250 baud on a PAL machine: 113 colour clocks a bit. */
#define SERPER 112u
#define BIT 113u
#define FRAME 71051u
#define TBE RIGEL_PAULA_SERIAL_INTREQ_TBE
#define RBF RIGEL_PAULA_SERIAL_INTREQ_RBF

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("line %d: %s\n", __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static RigelContext *create(rigel_u16 serper)
{
    rigel_config_t config = {0};
    RigelContext *ctx;

    config.video_std = RIGEL_VIDEO_PAL;
    ctx = rigel_create(&config);
    rigel_custom_write16(ctx, RIGEL_REG_SERPER, serper);
    return ctx;
}

/* To the next event, or on by one clock when there is one now. */
static void advance(RigelContext *ctx)
{
    rigel_cycle_t now = rigel_get_time(ctx), next = rigel_get_next_observable_deadline(ctx);
    rigel_step_until(ctx, next > now ? next : now + 1u);
}

/* A program that fills SERDAT whenever TBE says so, with a host
 * that reads once per video frame. */
static void test_steady(rigel_u32 seconds, rigel_u32 step)
{
    RigelContext *ctx = create(SERPER);
    rigel_cycle_t end = seconds * 3546895ull, previous = 0, frame = FRAME;
    rigel_u32 sent = 0, got = 0, wrong = 0, late = 0;
    static rigel_serial_word_t words[128];

    rigel_custom_write16(ctx, RIGEL_REG_INTREQ, 0x8000u | TBE);
    while (rigel_get_time(ctx) < end) {
        if ((rigel_get_intreq(ctx) & TBE) != 0u) {
            rigel_custom_write16(ctx, RIGEL_REG_INTREQ, TBE);
            rigel_custom_write16(ctx, RIGEL_REG_SERDAT, (rigel_u16)(0x100u | (sent++ & 0xffu)));
        }
        rigel_step(ctx, step);
        if (rigel_get_time(ctx) >= frame) {
            rigel_u32 count = rigel_serial_read_tx(ctx, words, 128u);
            frame += FRAME;
            for (rigel_u32 i = 0; i < count; i++, got++) {
                wrong += words[i].word != (0x100u | (got & 0xffu)) || words[i].bits != 10u;
                late += got != 0u && words[i].time - previous != 10u * BIT;
                previous = words[i].time;
            }
        }
    }
    CHECK(wrong == 0u);
    CHECK(late == 0u);
    CHECK(rigel_serial_tx_lost(ctx) == 0u);
    CHECK(got > seconds * 3138u - 70u && sent - got < 80u);
    rigel_destroy(ctx);
}

/* The word's last 1 ends it, and the deadline is its end. */
static void test_length(void)
{
    static const struct { rigel_u16 word; rigel_u8 bits; } cases[] = {
        {0x0155u, 10u}, {0x0355u, 11u}, {0x0255u, 11u}, {0x0041u, 8u}, {0xffffu, 17u}, {0x0001u, 2u}};
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        RigelContext *ctx = create(SERPER);
        rigel_serial_word_t word;

        rigel_custom_write16(ctx, RIGEL_REG_SERDAT, cases[i].word);
        while (!rigel_serial_tx_available(ctx) && rigel_get_time(ctx) < 10000u) {
            CHECK((rigel_custom_read16(ctx, RIGEL_REG_SERDATR) & 0x1000u) == 0u);
            advance(ctx);
        }
        CHECK(rigel_serial_read_tx(ctx, &word, 1u) == 1u);
        CHECK(word.word == cases[i].word && word.bits == cases[i].bits);
        CHECK(word.time == cases[i].bits * BIT && rigel_get_time(ctx) == word.time);
        CHECK((rigel_custom_read16(ctx, RIGEL_REG_SERDATR) & 0x3000u) == 0x3000u);
        rigel_destroy(ctx);
    }
}

static void test_loss(void)
{
    RigelContext *ctx = create(0u);
    rigel_serial_word_t word;
    rigel_u8 byte;

    for (unsigned i = 0; i < 1030u; i++) {
        rigel_custom_write16(ctx, RIGEL_REG_SERDAT, (rigel_u16)(0x100u | (i & 0xffu)));
        rigel_step(ctx, 10u);
    }
    CHECK(rigel_serial_tx_lost(ctx) == 6u);
    CHECK(rigel_serial_read_tx(ctx, &word, 1u) == 1u && word.word == 0x100u);
    CHECK(rigel_serial_pop_tx_byte(ctx, &byte) && byte == 1u);
    rigel_reset(ctx);
    CHECK(rigel_serial_tx_lost(ctx) == 0u && !rigel_serial_tx_available(ctx));
    rigel_destroy(ctx);
}

/* RBF mirrors INTREQ, and the data can be read any number of times. */
static void test_flags(void)
{
    RigelContext *ctx = create(SERPER);

    rigel_serial_receive_byte(ctx, 0x55u);
    CHECK(rigel_custom_read16(ctx, RIGEL_REG_SERDATR) == 0x7955u);
    CHECK(rigel_custom_read16(ctx, RIGEL_REG_SERDATR) == 0x7955u);
    rigel_custom_write16(ctx, RIGEL_REG_INTREQ, TBE);
    CHECK(rigel_custom_read16(ctx, RIGEL_REG_SERDATR) == 0x7955u);
    rigel_custom_write16(ctx, RIGEL_REG_INTREQ, RBF);
    CHECK(rigel_custom_read16(ctx, RIGEL_REG_SERDATR) == 0x3955u);
    rigel_serial_receive_byte(ctx, 0x01u);
    rigel_serial_receive_byte(ctx, 0x02u);
    CHECK(rigel_custom_read16(ctx, RIGEL_REG_SERDATR) == 0xf902u);
    rigel_custom_write16(ctx, RIGEL_REG_INTREQ, RBF);
    CHECK((rigel_custom_read16(ctx, RIGEL_REG_SERDATR) & 0xc000u) == 0u);
    rigel_destroy(ctx);
}

/* Words arrive at the rate of SERPER, and an idle program is overrun. */
static void test_receive(rigel_u16 serper, unsigned bits, rigel_u16 mask, rigel_u16 stop)
{
    static const rigel_u16 words[] = {0x0f0u, 0x1a5u, 0x03cu};
    RigelContext *ctx = create(serper);

    CHECK(rigel_serial_write_rx(ctx, words, 3u) == 3u);
    for (unsigned i = 0; i < 3u; i++) {
        while ((rigel_get_intreq(ctx) & RBF) == 0u && rigel_get_time(ctx) < 10000u) {
            advance(ctx);
        }
        CHECK(rigel_get_time(ctx) == (i + 1u) * bits * BIT);
        CHECK((rigel_custom_read16(ctx, RIGEL_REG_SERDATR) & 0x83ffu) == ((words[i] & mask) | stop));
        rigel_custom_write16(ctx, RIGEL_REG_INTREQ, RBF);
    }
    CHECK(rigel_serial_write_rx(ctx, words, 2u) == 2u);
    rigel_step(ctx, 2u * bits * BIT);
    CHECK((rigel_custom_read16(ctx, RIGEL_REG_SERDATR) & 0xc000u) == 0xc000u);
    rigel_destroy(ctx);
}

int main(int argc, char **argv)
{
    (void)argv;
    test_steady(1u, 5u);
    test_steady(argc > 1 ? 60u : 5u, 700u);    /* any argument: the full minute */
    test_length();
    test_loss();
    test_flags();
    test_receive(SERPER, 10u, 0x0ffu, 0x100u);
    test_receive(0x8000u | SERPER, 11u, 0x1ffu, 0x200u);
    return failures != 0;
}
