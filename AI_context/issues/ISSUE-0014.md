---
id: ISSUE-0014
title: "rigel_get_clock_hz() pairs naturally with rigel_cycles_to_us() and is off by two"
status: open
priority: medium
type: api
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - api
  - time
  - host-integration
related_files:
  - include/rigel/rigel_time.h
  - src/core/rigel.c
  - docs/timing_model.md
---

## What

`rigel_get_clock_hz()` returns the CPU-side rate (7093790 Hz PAL), while every
cycle count Rigel hands out -- `rigel_get_frame_cycles()`, `rigel_get_time()`,
the deadlines -- is in colour clocks, half that rate.
`docs/timing_model.md` says so and gives the fix (`clock_hz / 2`), but the
header does not, and the API invites the wrong pairing:

```c
/* Reads as "how long is a frame"; returns 10 ms for a 20 ms PAL frame */
rigel_cycles_to_us(rigel_get_frame_cycles(rigel), rigel_get_clock_hz(rigel));
```

The AROS m68kemu bridge wrote exactly that line to pace its display window,
and every program ran at double speed until a test asserted the frame time.
The documentation already notes that a drift correction built on the mix
"never converges"; a host only learns that by reading the timing model
rather than the header it is calling.

## Options

1. **Make the right call the obvious one:** add
   `rigel_u32 rigel_get_cck_hz(const RigelContext *ctx)` and, ideally,
   context-aware conversions such as
   `rigel_u64 rigel_ctx_cycles_to_us(const RigelContext *, rigel_cycle_t)`
   that cannot be fed the wrong rate.
2. **Document it where it is used:** put the "CPU rate, halve for the step
   unit" warning on `rigel_get_clock_hz()` and the "clock_hz is the step
   rate" requirement on `rigel_cycles_to_us()`/`rigel_us_to_cycles()` in
   `rigel_time.h`.
3. Both. Renaming `rigel_get_clock_hz()` to say "CPU" would be clearer still,
   but breaks every host.

A test converting `rigel_get_frame_cycles()` to microseconds through the
public API and asserting ~20 ms (PAL) and ~16.7 ms (NTSC) would pin whichever
is chosen.

## Notes

The m68kemu bridge uses `rigel_get_clock_hz(rigel) / 2` as the timing model
prescribes, and will switch to the new accessor if option 1 lands. Related:
[[ISSUE-0004]] (the earlier `clock_hz` default defect), [[ISSUE-0009]].
