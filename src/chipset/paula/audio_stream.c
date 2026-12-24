#include "paula/audio_stream.h"

#include <stddef.h>
#include <string.h>

/* Paula's converters produce a staircase that moves on the colour clock, far
 * above any output rate. Reading it once per output sample folds everything
 * above half the rate back into the audible range. Instead:
 *
 * 1. the staircase is averaged, exactly, over intervals of a quarter sample;
 * 2. a linear phase low-pass takes four of those to one output sample.
 *
 * Only integers are used, so every host computes the same samples. */

#define LEVEL_SHIFT 8       /* fraction bits of an interval's average */
#define COEFFICIENT_SHIFT 15
#define SUM_SHIFT 15        /* fraction bits kept of the low-pass output */

/* Half of a symmetric 64 tap sinc with a Blackman window, cut off at 0.42 of
 * the output rate. All 64 add up to 32768; their absolute values, to 49876. */
static const int16_t decimator[RIGEL_AUDIO_STREAM_TAPS / 2] = {
    0, 0, 1, 0, -4, -9, -13, -10, 6, 32, 56, 60, 28, -43, -131, -191,
    -170, -41, 176, 397, 501, 376, -12, -568, -1072, -1229, -784, 367,
    2097, 4055, 5759, 6750
};

/* The filter may overshoot its input by 49876/32768. With that much headroom
 * the loudest thing Paula can play, two channels on one side, still fits. */
#define PAULA_PEAK 16384
#define GAIN_SHIFT 16
#define GAIN ((int64_t)(((int64_t)32767 * 32768 << GAIN_SHIFT) / ((int64_t)PAULA_PEAK * 49876)))

/* The filter the power LED shows: second order, 3090 Hz, Q 0.66. The manual
 * describes its response as falling gradually from about 4 kHz, with little to
 * be heard above 7 kHz. */
#define LED_SHIFT 24
#define LED_ONE ((int64_t)1 << LED_SHIFT)
#define LED_HZ 3090
#define LED_DAMPING ((int64_t)25420024)       /* 1/Q */
#define PI_FIXED ((int64_t)52707179)

static int64_t led_multiply(int64_t a, int64_t b)
{
    return (a * b) / LED_ONE;
}

bool rigel_audio_stream_configure(rigel_audio_stream_t *stream, rigel_u32 rate_hz, rigel_u32 clock_hz)
{
    bool restart;

    if (stream == NULL || (rate_hz != 0u && (rate_hz < 8000u || rate_hz > 192000u)) || clock_hz == 0u) {
        return false;
    }
    /* From one rate to another nothing breaks: what is held of the current
     * interval is a fraction of it, whatever its length. */
    restart = stream->rate_hz == 0u || rate_hz == 0u || clock_hz != stream->clock_hz;
    stream->rate_hz = rate_hz;
    stream->clock_hz = clock_hz;
    if (rate_hz != 0u) {
        /* tan(x), x = pi * 3090 / rate; below 1.3, where a continued fraction
         * is exact to far more than the filter needs. */
        int64_t x = PI_FIXED * LED_HZ / rate_hz;
        int64_t xx = led_multiply(x, x);
        int64_t d = 7 * LED_ONE;

        d = 5 * LED_ONE - xx * LED_ONE / d;
        d = 3 * LED_ONE - xx * LED_ONE / d;
        d = LED_ONE - xx * LED_ONE / d;
        stream->led_g = x * LED_ONE / d;
        stream->led_a = LED_ONE * LED_ONE /
            (LED_ONE + led_multiply(stream->led_g, stream->led_g + LED_DAMPING));
    }
    if (restart) {
        rigel_audio_stream_reset(stream);
    }
    return true;
}

void rigel_audio_stream_reset(rigel_audio_stream_t *stream)
{
    if (stream != NULL) {
        stream->led_on = false;
        stream->filled = 0u;
        stream->intervals = 0u;
        (void)memset(stream->side, 0, sizeof(stream->side));
        stream->produced = stream->consumed = stream->lost = 0u;
    }
}

/* Always computed, so that turning the filter on does not click. */
static int64_t led_filter(const rigel_audio_stream_t *stream, rigel_audio_stream_side_t *side, int64_t in)
{
    int64_t high = in - side->led2;
    int64_t band = led_multiply(stream->led_a, side->led1 + led_multiply(stream->led_g, high));
    int64_t low = side->led2 + led_multiply(stream->led_g, band);

    side->led1 = 2 * band - side->led1;
    side->led2 = 2 * low - side->led2;
    return low;
}

static rigel_i16 output_sample(const rigel_audio_stream_t *stream, rigel_audio_stream_side_t *side)
{
    const unsigned mask = RIGEL_AUDIO_STREAM_TAPS - 1u;
    unsigned oldest = stream->intervals & mask;
    int64_t sum = 0;
    int64_t filtered;
    unsigned i;

    for (i = 0; i < RIGEL_AUDIO_STREAM_TAPS / 2u; ++i) {
        sum += (int64_t)decimator[i] *
            (side->history[(oldest + i) & mask] + side->history[(oldest + mask - i) & mask]);
    }
    sum /= 1 << (COEFFICIENT_SHIFT + LEVEL_SHIFT - SUM_SHIFT);
    filtered = led_filter(stream, side, sum);
    if (stream->led_on && stream->led_allowed) {
        sum = filtered;
    }
    sum = sum * GAIN / ((int64_t)1 << (SUM_SHIFT + GAIN_SHIFT));
    return (rigel_i16)(sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum);
}

static void end_interval(rigel_audio_stream_t *stream)
{
    unsigned i;

    for (i = 0; i < 2u; ++i) {
        rigel_audio_stream_side_t *side = &stream->side[i];

        side->history[stream->intervals & (RIGEL_AUDIO_STREAM_TAPS - 1u)] =
            (int32_t)(side->area * (1 << LEVEL_SHIFT) / (int64_t)stream->clock_hz);
        side->area = 0;
    }
    stream->intervals++;
    if (stream->intervals % RIGEL_AUDIO_STREAM_OVERSAMPLE == 0u) {
        rigel_i16 *frame = stream->frames[stream->produced % RIGEL_AUDIO_STREAM_FRAMES];

        frame[0] = output_sample(stream, &stream->side[0]);
        frame[1] = output_sample(stream, &stream->side[1]);
        stream->produced++;
        if (stream->produced - stream->consumed > RIGEL_AUDIO_STREAM_FRAMES) {
            stream->consumed++;
            stream->lost++;
        }
    }
}

/* Time is counted in 1/(4 x rate x clock) seconds, clock being the CPU-side
 * rate that Rigel reports, two for each colour clock. A colour clock is then
 * 8 x rate units and an interval clock units, so neither is ever rounded. */
void rigel_audio_stream_hold(rigel_audio_stream_t *stream, int32_t left, int32_t right, rigel_u32 cck)
{
    rigel_u64 units;

    if (stream->rate_hz == 0u) {
        return;
    }
    units = (rigel_u64)cck * stream->rate_hz * (2u * RIGEL_AUDIO_STREAM_OVERSAMPLE);
    while (units > 0u) {
        rigel_u64 part = stream->clock_hz - stream->filled;

        if (part > units) {
            part = units;
        }
        stream->side[0].area += (int64_t)left * (int64_t)part;
        stream->side[1].area += (int64_t)right * (int64_t)part;
        stream->filled += part;
        units -= part;
        if (stream->filled == stream->clock_hz) {
            stream->filled = 0u;
            end_interval(stream);
        }
    }
}

rigel_u32 rigel_audio_stream_available(const rigel_audio_stream_t *stream)
{
    return (rigel_u32)(stream->produced - stream->consumed);
}

rigel_u32 rigel_audio_stream_read(rigel_audio_stream_t *stream, rigel_i16 *out, rigel_u32 max_frames)
{
    rigel_u32 count = 0;

    while (count < max_frames && stream->consumed != stream->produced) {
        const rigel_i16 *frame = stream->frames[stream->consumed % RIGEL_AUDIO_STREAM_FRAMES];

        out[count * 2u] = frame[0];
        out[count * 2u + 1u] = frame[1];
        stream->consumed++;
        count++;
    }
    return count;
}
