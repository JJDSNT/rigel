---
id: ISSUE-0018
title: "Audio interrupts are never raised: the Paula audio IRQ sink is not wired"
status: open
priority: high
type: bug
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - audio
  - paula
  - interrupts
related_files:
  - src/chipset/paula/audio.c
  - src/chipset/paula/paula_state.c
  - src/core/rigel.c
---

## What

`audio.c` raises `AUDxINT` through `audio->irq.raise` when a channel's
length counter reaches zero, but nothing ever installs that sink:

```sh
$ git grep -n audio_set_irq_sink -- src
src/chipset/paula/audio.c:83:void audio_set_irq_sink(audio_state_t *audio, rigel_audio_irq_sink_t sink)
src/chipset/paula/audio.h:48:void audio_set_irq_sink(audio_state_t *audio, rigel_audio_irq_sink_t sink);
```

The disk and serial sinks are wired next to each other in `rigel.c`
(`rigel_paula_set_disk_irq_sink`, `rigel_paula_set_serial_irq_sink`); audio
has no counterpart, so `irq.raise` stays NULL and `INTREQ` bits 7-10 are
never set by audio DMA.

## Observed

The AROS m68kemu test plays a 32-byte square wave on channel 0 at period
252 with `INTENA` `AUD0` enabled and a level 4 handler installed. Paula's
output is correct (439.8 Hz on the left, silence on the right), so the
channel keeps reloading through the length-zero path that would raise the
interrupt, but over one second the handler counts 0 block interrupts
instead of about 440.

## Impact

Anything that feeds audio from interrupts stalls or plays once: music
replay routines that queue the next block on `AUDxINT`, AmigaOS's
`audio.device`, sound effects that chain samples.

## Fix

Wire an audio IRQ sink that raises Paula `INTREQ` the way the disk and
serial sinks do, in the same place in `rigel.c`, and add a test that plays a
short block with `AUD0` enabled and observes `INTREQ` bit 7 and the IPL.

## Verified fix

Wiring the sink in a scratch copy, right after the serial sink in
`rigel_chipset_wire()`, makes the AROS test pass with 440 block interrupts
per second:

```c
static void audio_raise(void *opaque, rigel_u16 mask)
{
    rigel_chipset_raise_irq_source(&((RigelContext *)opaque)->chipset, mask);
}
...
    rigel_audio_irq_sink_t audio_sink = { ctx, audio_raise };
    audio_set_irq_sink(&ctx->chipset.paula.audio, audio_sink);
```

A proper fix would follow the disk/serial pattern
(`rigel_paula_set_audio_irq_sink()`, `rigel_paula_audio_irq_sink()`).
