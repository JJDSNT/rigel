---
id: ISSUE-0017
title: "No audio stream: every host polls rigel_get_audio_sample() itself"
status: open
priority: medium
type: enhancement
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - audio
  - paula
  - api
  - host-integration
related_files:
  - include/rigel/rigel_audio.h
  - src/core/rigel.c
  - harness/harness.c
---

## What

The only audio output is `rigel_get_audio_sample()`, the mixed level at the
current instant. To produce a stream at a fixed rate, every host
re-implements the same loop: accumulate chipset time per step and poll the
level whenever a sample period has passed. Rigel's own harness does it
(`harness_advance_audio()`), and so does the AROS m68kemu bridge.

Polling after a step has two costs:

- **Timing is quantised to the step.** Every sample inside one step carries
  the level at the end of that step. With per-instruction steps that is a
  few colour clocks, harmless; a host that batches steps (as
  [[ISSUE-0009]] item 1 wants deadlines to allow) gets audio jitter in
  proportion to the batch.
- **Duplicated policy.** Rate conversion, the accumulator and what to do
  with `RIGEL_EVENT_AUDIO_READY` (raised per Paula output period, but not
  needed by a polling host) live in every host.

## What would fix it

A stream that Rigel fills itself, at the instant each sample falls due:

```c
/* Configure once: output rate in Hz (0 = off) */
void rigel_audio_set_rate(RigelContext *ctx, rigel_u32 rate_hz);

/* Drain up to max frames of interleaved stereo produced since the last
 * call; returns the number written. */
rigel_u32 rigel_audio_read(RigelContext *ctx, rigel_i16 *out, rigel_u32 max);
```

with a bounded internal ring and a defined policy when the host does not
drain (drop oldest, report overruns). `rigel_get_audio_sample()` stays for
hosts that want the raw level.

This is the "answer questions, don't expose internals" shape of
[[ISSUE-0009]]: Rigel owns when a sample is taken; the host only collects
them. Per-voice output ([[ISSUE-0007]]) is a separate question.

## Notes

The AROS bridge samples at 22050 Hz on CPU cycles against
`rigel_get_clock_hz()` and hands each frame's batch to AHI; it would switch
to the stream and drop its accumulator.
