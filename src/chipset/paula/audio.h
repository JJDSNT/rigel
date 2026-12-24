#ifndef RIGEL_PAULA_AUDIO_H
#define RIGEL_PAULA_AUDIO_H

#include <stdbool.h>

#include "paula/audio_stream.h"
#include "rigel/rigel_config.h"
#include "rigel/rigel_types.h"

/* Paula's four audio channels, after the Amiga Hardware Reference Manual,
 * chapter 5, "The Audio State Machine" and figure 5-8. The names of the
 * manual's signals are used in audio.c. */

enum {
    RIGEL_PAULA_AUDIO_CHANNELS = 4
};

/* The manual's state numbers. */
typedef enum rigel_audio_state {
    RIGEL_AUDIO_IDLE      = 0, /* 000 */
    RIGEL_AUDIO_DMA_FIRST = 1, /* 001: waits for the word that is discarded */
    RIGEL_AUDIO_OUT_HIGH  = 2, /* 010: high byte at the converter */
    RIGEL_AUDIO_OUT_LOW   = 3, /* 011: low byte at the converter */
    RIGEL_AUDIO_DMA_BLOCK = 5  /* 101: waits for the block's first word */
} rigel_audio_state_t;

typedef void (*rigel_audio_irq_raise_fn)(void *opaque, rigel_u16 mask);
typedef bool (*rigel_audio_irq_pending_fn)(void *opaque, rigel_u16 mask);

typedef struct rigel_audio_irq_sink {
    void *opaque;
    rigel_audio_irq_raise_fn raise;     /* AUDxIR */
    rigel_audio_irq_pending_fn pending; /* AUDxIP */
} rigel_audio_irq_sink_t;

typedef struct rigel_audio_channel {
    /* Latches the processor writes. */
    rigel_u32 audlc;
    rigel_u16 audlen;
    rigel_u16 audper;
    rigel_u16 audvol;
    rigel_u16 auddat;          /* holding latch, also loaded by DMA */

    /* What the channel is working with. */
    rigel_audio_state_t state;
    rigel_u32 current_ptr;
    rigel_u16 current_length;  /* 0 stands for 65536 words */
    rigel_u32 period_counter;  /* colour clocks left, in the two OUT states */
    rigel_u16 current_volume;
    rigel_u16 buffer;
    int8_t current_sample;     /* held when the channel stops, as Paula does */

    bool intreq2;              /* interrupt due at the next word */
    bool dma_request;          /* AUDxDR, not yet sent to Agnus */
    bool dma_latched;          /* Agnus serves it at the channel's slot */
} rigel_audio_channel_t;

typedef struct audio_state {
    rigel_audio_channel_t ch[RIGEL_PAULA_AUDIO_CHANNELS];
    rigel_u32 pending_cck;     /* elapsed, not yet applied to the channels */
    int16_t mixed_left;
    int16_t mixed_right;
    bool sample_ready;         /* a period elapsed; cleared by rigel_step */
    rigel_u16 dmacon;
    rigel_u16 adkcon;
    rigel_audio_irq_sink_t irq;
    rigel_audio_stream_t stream;
} audio_state_t;

/* Reset keeps the interrupt sink and the stream's configuration. */
void audio_reset(audio_state_t *audio);
void audio_set_irq_sink(audio_state_t *audio, rigel_audio_irq_sink_t sink);

/* Time is applied lazily. The slot scheduler counts every colour clock, and
 * whatever can see or change a channel brings the channels up to date first,
 * so a long step gives the same result as many short ones. */
static inline void audio_elapse_cck(audio_state_t *audio)
{
    audio->pending_cck++;
}
void audio_sync(audio_state_t *audio);

/* AUDxON is DMAEN and AUDxEN together; the edges act at once. */
void audio_set_dmacon(audio_state_t *audio, rigel_u16 dmacon);
void audio_set_adkcon(audio_state_t *audio, rigel_u16 adkcon);
void audio_write_lch(audio_state_t *audio, int channel, rigel_u16 value);
void audio_write_lcl(audio_state_t *audio, int channel, rigel_u16 value);
void audio_write_len(audio_state_t *audio, int channel, rigel_u16 value);
void audio_write_per(audio_state_t *audio, int channel, rigel_u16 value);
void audio_write_vol(audio_state_t *audio, int channel, rigel_u16 value);
void audio_write_dat(audio_state_t *audio, int channel, rigel_u16 value);

/* Requests go to Agnus once per horizontal line. A request that was sent is
 * served even if DMACON has turned the channel off since. */
void audio_dma_line_start(audio_state_t *audio);
bool audio_dma_wants_slot(const audio_state_t *audio, int channel);
void audio_dma_step_slot(audio_state_t *audio, int channel, rigel_chip_ram_if_t mem);

int16_t audio_left(const audio_state_t *audio);
int16_t audio_right(const audio_state_t *audio);
rigel_u32 audio_cycles_to_next_event(const audio_state_t *audio);

#endif
