#include "paula/audio.h"

#include "debug/log.h"

#include <stddef.h>
#include <string.h>

/* Bounds each kind of trace event. Generous, because period events alone fire
 * every few hundred colour clocks on each channel. */
#define AUDIO_TRACE_LIMIT 1000000u

#define AUDIO_DMAEN     0x0200u
#define AUDIO_PTR_MASK  0x001ffffeu
#define AUDIO_PERIOD_MAX 65536u

static void audio_trace(rigel_log_event_id_t id, const char *name, unsigned *count,
                        rigel_u32 a, rigel_u32 b, rigel_u32 c, rigel_u32 d)
{
    if (*count < AUDIO_TRACE_LIMIT) {
        rigel_log_event_t event = { id, name, { a, b, c, d }, 4u };

        (*count)++;
        rigel_log_event(&event);
    }
}

static bool audio_valid_channel(int channel)
{
    return channel >= 0 && channel < RIGEL_PAULA_AUDIO_CHANNELS;
}

static rigel_audio_channel_t *audio_channel(audio_state_t *audio, int channel)
{
    return audio != NULL && audio_valid_channel(channel) ? &audio->ch[channel] : NULL;
}

/* ---- The manual's conditions ---- */

static bool audx_on(const audio_state_t *audio, int channel)
{
    rigel_u16 mask = (rigel_u16)(AUDIO_DMAEN | (1u << channel));

    return (audio->dmacon & mask) == mask;
}

static rigel_u16 audx_irq_bit(int channel)
{
    return (rigel_u16)(0x0080u << channel);
}

static bool audx_ip(const audio_state_t *audio, int channel)
{
    return audio->irq.pending != NULL &&
        audio->irq.pending(audio->irq.opaque, audx_irq_bit(channel));
}

static bool audx_av(const audio_state_t *audio, int channel)
{
    return (audio->adkcon & (0x01u << channel)) != 0;
}

static bool audx_ap(const audio_state_t *audio, int channel)
{
    return (audio->adkcon & (0x10u << channel)) != 0;
}

/* "No attach stuff or else attach volume." */
static bool audx_napnav(const audio_state_t *audio, int channel)
{
    return !audx_ap(audio, channel) || audx_av(audio, channel);
}

static bool audx_outputs(const rigel_audio_channel_t *ch)
{
    return ch->state == RIGEL_AUDIO_OUT_HIGH || ch->state == RIGEL_AUDIO_OUT_LOW;
}

/* ---- The manual's actions ---- */

static void audx_ir(audio_state_t *audio, int channel)
{
    static unsigned traced;

    audio_trace(RIGEL_LOG_EVENT_AUDIO_IRQ, "audio_irq", &traced,
                (rigel_u32)channel, audx_irq_bit(channel), 0u, 0u);
    if (audio->irq.raise != NULL) {
        audio->irq.raise(audio->irq.opaque, audx_irq_bit(channel));
    }
}

static rigel_u16 audio_volume(rigel_u16 value)
{
    value &= 0x007fu;
    return value > 64u ? 64u : value;
}

/* The volume latch reaches the converter with the next byte, so that a change
 * never splits one. Idle channels only hold a level: there it acts at once. */
static void volcntrld(rigel_audio_channel_t *ch)
{
    ch->current_volume = ch->audvol;
}

static void percntrld(rigel_audio_channel_t *ch)
{
    ch->period_counter = ch->audper != 0 ? ch->audper : AUDIO_PERIOD_MAX;
}

static bool lenfin(const rigel_audio_channel_t *ch)
{
    return ch->current_length == 1u;
}

/* AUDxDSR: back to the start of the block the processor wrote last. */
static void audio_restart_block(rigel_audio_channel_t *ch, int channel)
{
    static unsigned traced;

    ch->current_ptr = ch->audlc & AUDIO_PTR_MASK;
    audio_trace(RIGEL_LOG_EVENT_AUDIO_RELOAD, "audio_reload", &traced,
                (rigel_u32)channel, ch->current_ptr, ch->audlen, 0u);
}

/* An attached channel feeds the next one's latch instead of its converter. */
static void pbufld1(audio_state_t *audio, int channel)
{
    rigel_audio_channel_t *ch = &audio->ch[channel];

    if (!audx_av(audio, channel)) {
        ch->buffer = ch->auddat;
    } else if (channel + 1 < RIGEL_PAULA_AUDIO_CHANNELS) {
        audio_write_vol(audio, channel + 1, ch->auddat);
    }
}

static void pbufld2(audio_state_t *audio, int channel)
{
    if (channel + 1 < RIGEL_PAULA_AUDIO_CHANNELS) {
        audio->ch[channel + 1].audper = audio->ch[channel].auddat;
    }
}

static void audio_enter_high(rigel_audio_channel_t *ch)
{
    ch->state = RIGEL_AUDIO_OUT_HIGH;
    ch->current_sample = (int8_t)(ch->buffer >> 8);
    volcntrld(ch);
    percntrld(ch);
}

static void audio_enter_low(rigel_audio_channel_t *ch)
{
    ch->state = RIGEL_AUDIO_OUT_LOW;
    ch->current_sample = (int8_t)(ch->buffer & 0xffu);
    volcntrld(ch);
    percntrld(ch);
}

static void audio_enter_idle(rigel_audio_channel_t *ch)
{
    ch->state = RIGEL_AUDIO_IDLE;
    ch->intreq2 = false;
}

/* The request and interrupt due when a word, or in attach period mode half a
 * word, has been taken. */
static void audio_request_next(audio_state_t *audio, int channel)
{
    rigel_audio_channel_t *ch = &audio->ch[channel];

    if (!audx_on(audio, channel)) {
        audx_ir(audio, channel);
        return;
    }
    ch->dma_request = true;
    if (ch->intreq2) {
        ch->intreq2 = false;
        audx_ir(audio, channel);
    }
}

/* ---- Transitions ---- */

static void audio_perfin(audio_state_t *audio, int channel)
{
    rigel_audio_channel_t *ch = &audio->ch[channel];

    if (ch->state == RIGEL_AUDIO_OUT_HIGH) {            /* 010 -> 011 */
        if (audx_ap(audio, channel)) {
            pbufld2(audio, channel);
            audio_request_next(audio, channel);
        }
        audio_enter_low(ch);
    } else if (audx_on(audio, channel) || !audx_ip(audio, channel)) { /* 011 -> 010 */
        pbufld1(audio, channel);
        if (audx_napnav(audio, channel)) {
            audio_request_next(audio, channel);
        }
        audio_enter_high(ch);
    } else {                                            /* 011 -> 000 */
        audio_enter_idle(ch);
    }
}

/* AUDxDAT: a word from the processor, the Copper or the channel's DMA slot. */
static void audio_data(audio_state_t *audio, int channel, rigel_u16 value)
{
    rigel_audio_channel_t *ch = &audio->ch[channel];

    ch->auddat = value;
    if (!audx_on(audio, channel)) {
        if (ch->state == RIGEL_AUDIO_IDLE && !audx_ip(audio, channel)) { /* 000 -> 010 */
            pbufld1(audio, channel);
            audio_enter_high(ch);
            audx_ir(audio, channel);
        }
        return;
    }
    switch (ch->state) {
    case RIGEL_AUDIO_DMA_FIRST:                         /* 001 -> 101 */
        /* This word came from wherever the pointer had stopped: it only
         * starts the pipeline. The restart request takes effect behind it. */
        audio_restart_block(ch, channel);
        if (!lenfin(ch)) {
            ch->current_length--;
        }
        ch->dma_request = true;
        ch->state = RIGEL_AUDIO_DMA_BLOCK;
        audx_ir(audio, channel);
        break;
    case RIGEL_AUDIO_DMA_BLOCK:                         /* 101 -> 010 */
        pbufld1(audio, channel);
        if (audx_napnav(audio, channel)) {
            ch->dma_request = true;
        }
        audio_enter_high(ch);
        break;
    case RIGEL_AUDIO_OUT_HIGH:
    case RIGEL_AUDIO_OUT_LOW:
        if (lenfin(ch)) {
            ch->current_length = ch->audlen;            /* lencntrld */
            audio_restart_block(ch, channel);
            ch->intreq2 = true;
        } else {
            ch->current_length--;                       /* lencount */
        }
        break;
    case RIGEL_AUDIO_IDLE:
        break;
    }
}

/* ---- Output ---- */

/* In converter units, -8192 to 8128. An attached channel is silent. */
static int32_t audio_level(const audio_state_t *audio, int channel)
{
    if (audx_av(audio, channel) || audx_ap(audio, channel)) {
        return 0;
    }
    return (int32_t)audio->ch[channel].current_sample * audio->ch[channel].current_volume;
}

static void audio_mix(const audio_state_t *audio, int32_t *left, int32_t *right)
{
    *left = audio_level(audio, 0) + audio_level(audio, 3);
    *right = audio_level(audio, 1) + audio_level(audio, 2);
}

/* Two channels at full volume are exactly full scale: nothing is clipped. */
static void audio_update_levels(audio_state_t *audio)
{
    int32_t left;
    int32_t right;

    audio_mix(audio, &left, &right);
    audio->mixed_left = (int16_t)(left * 2);
    audio->mixed_right = (int16_t)(right * 2);
}

void audio_sync(audio_state_t *audio)
{
    rigel_u32 remaining;

    if (audio == NULL) {
        return;
    }
    remaining = audio->pending_cck;
    audio->pending_cck = 0;

    while (remaining > 0) {
        rigel_u32 step = remaining;
        int32_t left;
        int32_t right;
        int channel;

        for (channel = 0; channel < RIGEL_PAULA_AUDIO_CHANNELS; ++channel) {
            const rigel_audio_channel_t *ch = &audio->ch[channel];

            if (audx_outputs(ch) && ch->period_counter < step) {
                step = ch->period_counter;
            }
        }
        audio_mix(audio, &left, &right);
        rigel_audio_stream_hold(&audio->stream, left, right, step);
        remaining -= step;

        for (channel = 0; channel < RIGEL_PAULA_AUDIO_CHANNELS; ++channel) {
            rigel_audio_channel_t *ch = &audio->ch[channel];

            if (audx_outputs(ch)) {
                ch->period_counter -= step;
                if (ch->period_counter == 0) {
                    static unsigned traced;

                    audio_trace(RIGEL_LOG_EVENT_AUDIO_PERIOD, "audio_period", &traced,
                                (rigel_u32)channel, ch->audper, 0u, 0u);
                    audio_perfin(audio, channel);
                    audio->sample_ready = true;
                }
            }
        }
    }
    audio_update_levels(audio);
}

void audio_reset(audio_state_t *audio)
{
    rigel_audio_irq_sink_t irq;
    rigel_audio_stream_t *stream;

    if (audio == NULL) {
        return;
    }

    irq = audio->irq;
    stream = &audio->stream;
    rigel_audio_stream_reset(stream);
    (void)memset(audio, 0, offsetof(audio_state_t, stream));
    audio->irq = irq;
}

void audio_set_irq_sink(audio_state_t *audio, rigel_audio_irq_sink_t sink)
{
    if (audio != NULL) {
        audio->irq = sink;
    }
}

/* ---- Registers ---- */

void audio_set_dmacon(audio_state_t *audio, rigel_u16 dmacon)
{
    int channel;

    if (audio == NULL || audio->dmacon == dmacon) {
        return;
    }
    audio_sync(audio);
    audio->dmacon = dmacon;
    for (channel = 0; channel < RIGEL_PAULA_AUDIO_CHANNELS; ++channel) {
        rigel_audio_channel_t *ch = &audio->ch[channel];

        if (audx_on(audio, channel)) {
            if (ch->state == RIGEL_AUDIO_IDLE) {        /* 000 -> 001 */
                ch->current_length = ch->audlen;
                ch->dma_request = true;
                ch->state = RIGEL_AUDIO_DMA_FIRST;
            }
        } else if (ch->state == RIGEL_AUDIO_DMA_FIRST || ch->state == RIGEL_AUDIO_DMA_BLOCK) {
            audio_enter_idle(ch);
        }
        /* While it outputs, a channel looks at AUDxON only between words. */
    }
}

void audio_set_adkcon(audio_state_t *audio, rigel_u16 adkcon)
{
    if (audio == NULL || audio->adkcon == adkcon) {
        return;
    }
    audio_sync(audio);
    audio->adkcon = adkcon;
    audio_update_levels(audio);
}

/* The location and length latches are only read when a block starts, which can
 * only happen in audio_sync(), audio_data() or audio_set_dmacon(). */
void audio_write_lch(audio_state_t *audio, int channel, rigel_u16 value)
{
    rigel_audio_channel_t *ch = audio_channel(audio, channel);

    if (ch != NULL) {
        audio_sync(audio);
        ch->audlc = (ch->audlc & 0x0000ffffu) | ((rigel_u32)value << 16);
    }
}

void audio_write_lcl(audio_state_t *audio, int channel, rigel_u16 value)
{
    rigel_audio_channel_t *ch = audio_channel(audio, channel);

    if (ch != NULL) {
        audio_sync(audio);
        ch->audlc = (ch->audlc & 0xffff0000u) | (value & 0xfffeu);
    }
}

void audio_write_len(audio_state_t *audio, int channel, rigel_u16 value)
{
    rigel_audio_channel_t *ch = audio_channel(audio, channel);

    if (ch != NULL) {
        audio_sync(audio);
        ch->audlen = value;
    }
}

void audio_write_per(audio_state_t *audio, int channel, rigel_u16 value)
{
    static unsigned traced;
    rigel_audio_channel_t *ch = audio_channel(audio, channel);

    if (ch != NULL) {
        audio_sync(audio);
        ch->audper = value;
        audio_trace(RIGEL_LOG_EVENT_AUDIO_PER_WRITE, "audio_per_write", &traced,
                    (rigel_u32)channel, value, 0u, 0u);
    }
}

/* Also reached from pbufld1(), inside audio_sync(): nothing is pending then. */
void audio_write_vol(audio_state_t *audio, int channel, rigel_u16 value)
{
    rigel_audio_channel_t *ch = audio_channel(audio, channel);

    if (ch != NULL) {
        audio_sync(audio);
        ch->audvol = audio_volume(value);
        if (!audx_outputs(ch)) {
            volcntrld(ch);
            audio_update_levels(audio);
        }
    }
}

void audio_write_dat(audio_state_t *audio, int channel, rigel_u16 value)
{
    static unsigned traced;

    if (audio == NULL || !audio_valid_channel(channel)) {
        return;
    }
    audio_sync(audio);
    audio_trace(RIGEL_LOG_EVENT_AUDIO_DAT_WRITE, "audio_dat_write", &traced,
                (rigel_u32)channel, value, 0u, 0u);
    audio_data(audio, channel, value);
    audio_update_levels(audio);
}

/* ---- DMA ---- */

void audio_dma_line_start(audio_state_t *audio)
{
    int channel;

    if (audio == NULL) {
        return;
    }
    audio_sync(audio);
    for (channel = 0; channel < RIGEL_PAULA_AUDIO_CHANNELS; ++channel) {
        rigel_audio_channel_t *ch = &audio->ch[channel];

        ch->dma_latched = ch->dma_latched || ch->dma_request;
        ch->dma_request = false;
    }
}

bool audio_dma_wants_slot(const audio_state_t *audio, int channel)
{
    return audio != NULL && audio_valid_channel(channel) && audio->ch[channel].dma_latched;
}

void audio_dma_step_slot(audio_state_t *audio, int channel, rigel_chip_ram_if_t mem)
{
    static unsigned traced;
    rigel_audio_channel_t *ch = audio_channel(audio, channel);
    rigel_u32 address;
    rigel_u16 word;

    if (ch == NULL || !ch->dma_latched || mem.read16 == NULL) {
        return;
    }
    audio_sync(audio);
    ch->dma_latched = false;
    address = ch->current_ptr;
    word = mem.read16(mem.opaque, address);
    ch->current_ptr = (address + 2u) & AUDIO_PTR_MASK;
    audio_trace(RIGEL_LOG_EVENT_AUDIO_FETCH, "audio_fetch", &traced,
                (rigel_u32)channel, address, word, ch->current_length);
    audio_data(audio, channel, word);
    audio_update_levels(audio);
}

/* ---- Queries ---- */

int16_t audio_left(const audio_state_t *audio)
{
    return audio != NULL ? audio->mixed_left : 0;
}

int16_t audio_right(const audio_state_t *audio)
{
    return audio != NULL ? audio->mixed_right : 0;
}

/* DMA arrivals follow the line, which is a deadline of its own. */
rigel_u32 audio_cycles_to_next_event(const audio_state_t *audio)
{
    rigel_u32 min = 0xffffffffu;
    int channel;

    if (audio == NULL) {
        return min;
    }
    for (channel = 0; channel < RIGEL_PAULA_AUDIO_CHANNELS; ++channel) {
        const rigel_audio_channel_t *ch = &audio->ch[channel];

        if (audx_outputs(ch) && ch->period_counter < min) {
            min = ch->period_counter;
        }
    }
    return min;
}
