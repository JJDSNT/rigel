#ifndef RIGEL_AGNUS_COPPER_H
#define RIGEL_AGNUS_COPPER_H

#include <stdbool.h>
#include "rigel/rigel_types.h"

typedef struct copper_state {
    rigel_u32 cop1lc;
    rigel_u32 cop2lc;
    rigel_u32 program_counter;
    rigel_u16 wait_hpos;
    rigel_u16 wait_vpos;
    rigel_u16 wait_vpmask;   /* VP mask from IR2[15:8]; 0xFF = compare all 8 vpos bits */
    rigel_u16 wait_hpmask;   /* HP mask from IR2[7:1];  0xFE = compare all 7 hpos bits */
    rigel_u16 copcon;          /* COPCON register: bit 1 = CDANG (allow writes < 0x40) */
    bool waiting;
    bool wait_blitter;
    bool stopped_until_vbl;
    bool enabled;
    bool triggered;
    bool event_latched;   /* set on every MOVE/WAIT-release; cleared by rigel_step */
    bool fetch_pending;
    /* One word in a bus cycle: the first word of the instruction being read. */
    rigel_u16 ir1;
    bool second_word;     /* the first word is in ir1, the second comes next */
    rigel_u8 hold;        /* copper cycles to let pass before the next step */
    bool skip_pending;    /* a SKIP decides one cycle before the next instruction is read */
    rigel_u16 skip_ir1;
    rigel_u16 skip_ir2;
    bool suppress_move;   /* the SKIP was true: the next MOVE is read, not written */
} copper_state_t;

/* The copper has every second colour clock. Counted as the hardware does, four clocks
 * ahead of the positions of the DMA diagram used here, it reads on the even ones; a
 * line of 227 clocks goes from an even clock to an even clock, and the first of the two
 * is lost. */
static inline bool copper_bus_cycle(rigel_u16 hpos, rigel_u16 line_clocks)
{
    rigel_u16 h = (rigel_u16)((hpos + 4u) % line_clocks);

    return (h & 1u) == 0u && !(h == 0u && (line_clocks & 1u) != 0u);
}

/* The position a WAIT or SKIP compares when it could use the bus at hpos: the clock
 * before, as the hardware counts it. */
static inline rigel_u16 copper_compare_hpos(rigel_u16 hpos, rigel_u16 line_clocks)
{
    return (rigel_u16)((hpos + 3u) % line_clocks);
}

/* A word to read now, as opposed to a step that only needs the cycle free. */
static inline bool copper_wants_bus(const copper_state_t *copper)
{
    return copper->enabled && !copper->stopped_until_vbl &&
        copper->fetch_pending && copper->hold == 0u;
}

/* Masked beam comparison used by both WAIT (domain step) and SKIP (service decode).
 * Returns true when the beam is at or past the given wait position after masking. */
static inline bool copper_beam_cmp(
    rigel_u16 vpos, rigel_u16 hpos,
    rigel_u16 wait_vpos, rigel_u16 wait_hpos,
    rigel_u16 vpmask, rigel_u16 hpmask)
{
    rigel_u16 beam16 = (rigel_u16)(((rigel_u16)(vpos & vpmask) << 8) | (hpos & hpmask & 0xFEu));
    rigel_u16 tgt16  = (rigel_u16)(((rigel_u16)(wait_vpos & vpmask) << 8) | (wait_hpos & hpmask & 0xFEu));
    return beam16 >= tgt16;
}

void copper_reset(copper_state_t *copper);
void copper_set_pointer_hi(rigel_u32 *ptr, rigel_u16 value);
void copper_set_pointer_lo(rigel_u32 *ptr, rigel_u16 value);
/* Restart copper from COP1LC at VBL; no-ops when cop1lc is 0. */
void copper_vbl_reload(copper_state_t *copper);

#endif
