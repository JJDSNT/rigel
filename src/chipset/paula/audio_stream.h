#ifndef RIGEL_PAULA_AUDIO_STREAM_H
#define RIGEL_PAULA_AUDIO_STREAM_H

#include <stdbool.h>
#include <stdint.h>

#include "rigel/rigel_types.h"

/* Paula's output as samples at a fixed rate, timed by the colour clock alone. */

enum {
    RIGEL_AUDIO_STREAM_FRAMES = 8192,   /* a power of two; 170 ms at 48 kHz */
    RIGEL_AUDIO_STREAM_OVERSAMPLE = 4,
    RIGEL_AUDIO_STREAM_TAPS = 64        /* a power of two */
};

typedef struct rigel_audio_stream_side {
    int64_t area;                             /* level x time in this interval */
    int32_t history[RIGEL_AUDIO_STREAM_TAPS];   /* the last intervals' averages */
    int64_t led1, led2;                       /* the filter's two integrators */
} rigel_audio_stream_side_t;

typedef struct rigel_audio_stream {
    /* Configuration, kept across reset. */
    rigel_u32 rate_hz;                          /* 0: off */
    rigel_u32 clock_hz;                         /* CPU side: 2 x colour clock */
    bool led_allowed;
    int64_t led_g, led_a;                     /* fixed point coefficients */

    bool led_on;
    rigel_u64 filled;                           /* of the current interval */
    rigel_u32 intervals;
    rigel_audio_stream_side_t side[2];
    rigel_u64 produced, consumed, lost;         /* frames */
    rigel_i16 frames[RIGEL_AUDIO_STREAM_FRAMES][2];
} rigel_audio_stream_t;

bool rigel_audio_stream_configure(rigel_audio_stream_t *stream, rigel_u32 rate_hz, rigel_u32 clock_hz);
void rigel_audio_stream_reset(rigel_audio_stream_t *stream);

/* The output keeps this level for that many colour clocks. */
void rigel_audio_stream_hold(rigel_audio_stream_t *stream, int32_t left, int32_t right, rigel_u32 cck);
rigel_u32 rigel_audio_stream_available(const rigel_audio_stream_t *stream);
rigel_u32 rigel_audio_stream_read(rigel_audio_stream_t *stream, rigel_i16 *out, rigel_u32 max_frames);

#endif
