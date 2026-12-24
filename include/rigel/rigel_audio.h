#ifndef RIGEL_AUDIO_H
#define RIGEL_AUDIO_H

#include "rigel_types.h"

typedef struct RigelContext RigelContext;

typedef struct rigel_audio_sample {
    rigel_i16 left;
    rigel_i16 right;
} rigel_audio_sample_t;

/*
 * Returns the current mixed stereo sample from Paula's four channels: 0 and 3
 * on the left, 1 and 2 on the right. Two channels at full volume are full
 * scale. This is the unfiltered level at this instant.
 * Call after rigel_step / rigel_step_until at whatever rate the host audio
 * callback requires. To play sound, prefer the stream below.
 */
rigel_audio_sample_t rigel_get_audio_sample(const RigelContext *ctx);

/*
 * The output as a stream, sampled by Rigel on its own clock.
 *
 * Frame n covers a fixed span of emulated time, 1/rate_hz seconds from
 * n / rate_hz after the stream was turned on or the context reset, whatever
 * the size of the steps. A host can therefore place sound against pictures by
 * counting frames, and never has to choose when to sample.
 *
 * The level is averaged and low-passed, so nothing above half the rate folds
 * back. The loudest signal four channels can make fits without clipping.
 */

/* 8000 to 192000 Hz, or 0 to turn the stream off, as it is at first. Turning it
 * on or off discards what was not read. Between two rates the stream goes on
 * without a break, so a host can follow a sound card whose clock differs from
 * its own by small changes. False, without effect, for any other rate. */
bool rigel_audio_set_rate(RigelContext *ctx, rigel_u32 rate_hz);

/* The low-pass filter that programs switch with the power LED (CIA-A PRA bit
 * 1, low for on). Allowed at first; FALSE leaves it out whatever they choose. */
void rigel_audio_allow_led_filter(RigelContext *ctx, bool allow);

rigel_u32 rigel_audio_available(const RigelContext *ctx);

/* Moves up to max_frames pairs, left then right, to out. Returns how many. */
rigel_u32 rigel_audio_read(RigelContext *ctx, rigel_i16 *out, rigel_u32 max_frames);

/* Frames discarded, oldest first, because the host left more than 8192
 * unread. Reading resumes after them. */
rigel_u64 rigel_audio_lost(const RigelContext *ctx);

#endif
