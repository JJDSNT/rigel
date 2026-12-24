#include "rigel/rigel_audio.h"
#include "rigel/rigel.h"

#include "core/rigel_context.h"
#include "chipset/paula/audio.h"

rigel_audio_sample_t rigel_get_audio_sample(const RigelContext *ctx)
{
    rigel_audio_sample_t sample;

    sample.left  = 0;
    sample.right = 0;

    if (ctx == NULL) {
        return sample;
    }

    sample.left  = audio_left(&ctx->chipset.paula.audio);
    sample.right = audio_right(&ctx->chipset.paula.audio);
    return sample;
}

bool rigel_audio_set_rate(RigelContext *ctx, rigel_u32 rate_hz)
{
    if (ctx == NULL) {
        return false;
    }
    audio_sync(&ctx->chipset.paula.audio);
    return rigel_audio_stream_configure(&ctx->chipset.paula.audio.stream, rate_hz,
                                        rigel_get_clock_hz(ctx));
}

void rigel_audio_allow_led_filter(RigelContext *ctx, bool allow)
{
    if (ctx != NULL) {
        ctx->chipset.paula.audio.stream.led_allowed = allow;
    }
}

rigel_u32 rigel_audio_available(const RigelContext *ctx)
{
    return ctx != NULL ? rigel_audio_stream_available(&ctx->chipset.paula.audio.stream) : 0u;
}

rigel_u32 rigel_audio_read(RigelContext *ctx, rigel_i16 *out, rigel_u32 max_frames)
{
    if (ctx == NULL || out == NULL) {
        return 0u;
    }
    return rigel_audio_stream_read(&ctx->chipset.paula.audio.stream, out, max_frames);
}

rigel_u64 rigel_audio_lost(const RigelContext *ctx)
{
    return ctx != NULL ? ctx->chipset.paula.audio.stream.lost : 0u;
}
