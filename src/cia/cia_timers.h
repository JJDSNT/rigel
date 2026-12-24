#ifndef RIGEL_CIA_TIMERS_H
#define RIGEL_CIA_TIMERS_H

#include <stdint.h>

typedef struct CIA_State CIA;

void    cia_timers_reset(CIA *cia);
void    cia_timers_step(CIA *cia, uint64_t ticks);
void    cia_timers_count_cnt(CIA *cia, uint32_t pulses);
void    cia_timers_advance_pb_outputs(CIA *cia);
int     cia_timers_read_reg(CIA *cia, uint8_t reg, uint8_t *value);
int     cia_timers_write_reg(CIA *cia, uint8_t reg, uint8_t value);

/* E clocks until a timer that counts them underflows next, or 0xffffffff. A timer B that
 * counts timer A's underflows changes only with these. */
uint32_t cia_timers_ticks_to_underflow(const CIA *cia);

#endif
