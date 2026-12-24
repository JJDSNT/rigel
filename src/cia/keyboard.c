#include "cia/keyboard.h"

#include <string.h>

#include "cia/cia_serial.h"

/* In colour clocks of a PAL machine; NTSC differs by 1%. */
enum {
    KEYBOARD_BYTE_CLOCKS    = 1703,     /* eight bits of 60 microseconds */
    KEYBOARD_BIT_CLOCKS     = 213,
    KEYBOARD_TIMEOUT_CLOCKS = 507206,   /* 143 milliseconds */
    KEYBOARD_LOST_SYNC_CODE = 0xF9
};

void keyboard_reset(Keyboard *keyboard)
{
    memset(keyboard, 0, sizeof(*keyboard));
}

bool keyboard_key(Keyboard *keyboard, uint8_t code)
{
    if (keyboard->written - keyboard->read >= RIGEL_KEYBOARD_QUEUE) {
        return false;
    }

    keyboard->queue[keyboard->written++ % RIGEL_KEYBOARD_QUEUE] = code;
    return true;
}

/* A 1 is a low line, so the CIA receives everything inverted. */
static void keyboard_bit(CIA *cia, unsigned bit)
{
    if ((cia->cra & CIA_CRA_SPMODE) != 0u) {
        return;     /* the port is an output: nothing is shifted in */
    }

    cia_serial_set_sp_input(cia, bit != 0u ? 0u : 1u);
    cia_serial_on_cnt_rising(cia);
    cia_serial_set_sp_input(cia, 1u);
}

/* Seven code bits from the highest down, then the up flag. */
static void keyboard_deliver(CIA *cia, uint8_t code)
{
    unsigned rotated = ((unsigned)code << 1) | (code >> 7);

    for (int i = 7; i >= 0; i--) {
        keyboard_bit(cia, (rotated >> i) & 1u);
    }
}

static bool keyboard_start(Keyboard *keyboard, const CIA *cia)
{
    /* The program holds the line down. */
    if ((cia->cra & CIA_CRA_SPMODE) != 0u) {
        return false;
    }

    if (keyboard->resend) {
        keyboard->code = keyboard->again;
        keyboard->resend = false;
    } else if (keyboard->read != keyboard->written) {
        keyboard->code = keyboard->queue[keyboard->read++ % RIGEL_KEYBOARD_QUEUE];
    } else {
        return false;
    }

    keyboard->state = KEYBOARD_SENDING;
    keyboard->remaining = KEYBOARD_BYTE_CLOCKS;
    return true;
}

void keyboard_step(Keyboard *keyboard, CIA *cia, uint32_t cycles)
{
    if (keyboard->state == KEYBOARD_IDLE && !keyboard_start(keyboard, cia)) {
        return;
    }

    while (cycles >= keyboard->remaining) {
        cycles -= keyboard->remaining;
        if (keyboard->state == KEYBOARD_SENDING) {
            keyboard_deliver(cia, keyboard->code);
            keyboard->state = KEYBOARD_WAITING;
            keyboard->remaining = KEYBOARD_TIMEOUT_CLOCKS;
        } else {
            keyboard_bit(cia, 1u);
            keyboard->state = KEYBOARD_LOST_SYNC;
            keyboard->remaining = KEYBOARD_BIT_CLOCKS + KEYBOARD_TIMEOUT_CLOCKS;
        }
    }
    keyboard->remaining -= cycles;
}

void keyboard_pulse(Keyboard *keyboard)
{
    if (keyboard->state == KEYBOARD_WAITING) {
        keyboard->state = KEYBOARD_IDLE;
    } else if (keyboard->state == KEYBOARD_LOST_SYNC) {
        /* If $F9 itself was not answered, the code after it is still due. */
        if (keyboard->code != KEYBOARD_LOST_SYNC_CODE) {
            keyboard->again = keyboard->code;
        }
        keyboard->resend = true;
        keyboard->code = KEYBOARD_LOST_SYNC_CODE;
        keyboard->state = KEYBOARD_SENDING;
        keyboard->remaining = KEYBOARD_BYTE_CLOCKS;
    }
}

uint32_t keyboard_cycles_to_next_event(const Keyboard *keyboard, const CIA *cia)
{
    if (keyboard->state != KEYBOARD_IDLE) {
        return keyboard->remaining;
    }
    if ((cia->cra & CIA_CRA_SPMODE) == 0u &&
        (keyboard->resend || keyboard->read != keyboard->written)) {
        return KEYBOARD_BYTE_CLOCKS;
    }
    return 0xffffffffu;
}
