#include "cia/cia.h"
#include "rigel/rigel.h"

#include <stdio.h>

/* The program's side: read the code, then pulse the line as the manual asks. */
#define BYTE_CLOCKS 1703u
#define TIMEOUT_CLOCKS 507206u

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("line %d: %s\n", __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

/* -1 when no code has arrived. Reading ICR clears it. */
static int received(RigelContext *ctx)
{
    if ((rigel_cia_read(ctx, 0u, CIA_REG_ICR) & CIA_ICR_SP) == 0u) {
        return -1;
    }
    unsigned wire = (unsigned)(rigel_cia_read(ctx, 0u, CIA_REG_SDR) ^ 0xffu);
    return (int)((wire >> 1) | ((wire & 1u) << 7));
}

static void answer(RigelContext *ctx)
{
    rigel_u8 cra = rigel_cia_read(ctx, 0u, CIA_REG_CRA);
    rigel_cia_write(ctx, 0u, CIA_REG_CRA, cra | CIA_CRA_SPMODE);
    rigel_step(ctx, 302u);      /* 85 microseconds */
    rigel_cia_write(ctx, 0u, CIA_REG_CRA, cra & (rigel_u8)~CIA_CRA_SPMODE);
}

static RigelContext *create(void)
{
    rigel_config_t config = {0};
    config.video_std = RIGEL_VIDEO_PAL;
    return rigel_create(&config);
}

/* Several keys at once arrive one by one, whatever the size of the steps. */
static void test_order(rigel_u32 step)
{
    static const int codes[] = {0x20, 0xa0, 0x59, 0xd9, 0x00, 0x80, 0x67, 0xe7};
    RigelContext *ctx = create();

    for (unsigned i = 0; i < 8u; i++) {
        CHECK(rigel_keyboard_inject(ctx, (rigel_u8)(codes[i] & 0x7f), codes[i] < 0x80));
    }
    for (unsigned i = 0; i < 8u; i++) {
        rigel_cycle_t start = rigel_get_time(ctx);
        int code = -1;
        while (code < 0 && rigel_get_time(ctx) - start < 20000u) {
            rigel_step(ctx, step);
            code = received(ctx);
        }
        CHECK(code == codes[i]);
        CHECK(rigel_get_time(ctx) - start >= BYTE_CLOCKS);
        CHECK(rigel_get_time(ctx) - start < BYTE_CLOCKS + step);
        /* Nothing more comes without an answer. */
        rigel_step(ctx, 100000u);
        CHECK(received(ctx) == -1);
        answer(ctx);
    }
    rigel_step(ctx, 100000u);
    CHECK(received(ctx) == -1);
    rigel_destroy(ctx);
}

static void test_deadline_and_interrupt(void)
{
    RigelContext *ctx = create();

    rigel_custom_write16(ctx, RIGEL_REG_INTENA, 0xc008u);
    rigel_cia_write(ctx, 0u, CIA_REG_ICR, CIA_ICR_SETCLR | CIA_ICR_SP);
    rigel_keyboard_inject(ctx, 0x59u, true);
    while (rigel_get_ipl(ctx) == 0u && rigel_get_time(ctx) < 10000u) {
        rigel_cycle_t now = rigel_get_time(ctx), next = rigel_get_next_deadline(ctx);
        rigel_step_until(ctx, next > now ? next : now + 1u);
    }
    CHECK(rigel_get_ipl(ctx) == 2u);
    CHECK(rigel_get_time(ctx) == BYTE_CLOCKS);
    rigel_destroy(ctx);
}

/* No answer for 143 ms: 1 bits, then $F9 and the same code again. */
static void test_lost_sync(void)
{
    RigelContext *ctx = create();

    rigel_keyboard_inject(ctx, 0x45u, true);
    rigel_keyboard_inject(ctx, 0x45u, false);
    rigel_step(ctx, BYTE_CLOCKS);
    CHECK(received(ctx) == 0x45);
    rigel_step(ctx, TIMEOUT_CLOCKS + 1000u);
    CHECK(received(ctx) == -1);
    answer(ctx);
    rigel_step(ctx, BYTE_CLOCKS);
    CHECK(received(ctx) == 0xf9);
    answer(ctx);
    rigel_step(ctx, BYTE_CLOCKS);
    CHECK(received(ctx) == 0x45);
    answer(ctx);
    rigel_step(ctx, BYTE_CLOCKS);
    CHECK(received(ctx) == 0xc5);
    rigel_destroy(ctx);
}

/* Eight 1 bits look like a key release to a program that never answered. */
static void test_garbage(void)
{
    RigelContext *ctx = create();

    rigel_keyboard_inject(ctx, 0x10u, true);
    rigel_step(ctx, BYTE_CLOCKS);
    CHECK(received(ctx) == 0x10);
    rigel_step(ctx, 9u * (TIMEOUT_CLOCKS + 213u));
    CHECK(received(ctx) == 0xff);
    rigel_destroy(ctx);
}

static void test_limits(void)
{
    RigelContext *ctx = create();
    unsigned accepted = 0;

    while (accepted < 100u && rigel_keyboard_inject(ctx, 1u, true)) {
        accepted++;
    }
    CHECK(accepted == 32u);
    rigel_reset(ctx);
    rigel_step(ctx, 10000u);
    CHECK(received(ctx) == -1);
    CHECK(rigel_keyboard_inject(ctx, 1u, true));
    CHECK(!rigel_keyboard_inject(NULL, 1u, true));

    /* While the program holds the line, the keyboard does not start. */
    rigel_cia_write(ctx, 0u, CIA_REG_CRA, CIA_CRA_SPMODE);
    rigel_step(ctx, 10000u);
    CHECK(received(ctx) == -1);
    rigel_cia_write(ctx, 0u, CIA_REG_CRA, 0u);
    rigel_step(ctx, BYTE_CLOCKS);
    CHECK(received(ctx) == 1);
    rigel_destroy(ctx);
}

int main(void)
{
    test_order(1u);
    test_order(7u);
    test_order(700u);
    test_deadline_and_interrupt();
    test_lost_sync();
    test_garbage();
    test_limits();
    return failures != 0;
}
