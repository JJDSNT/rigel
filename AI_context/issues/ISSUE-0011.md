---
id: ISSUE-0011
title: "Copper write tracing is always on for the first 512 writes, process-wide"
status: open
priority: low
type: bug
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - copper
  - tracing
  - logging
  - host-integration
related_files:
  - src/chipset/agnus/copper/copper_exec.c
  - src/debug/log.c
---

## What

`copper_exec.c` emits a structured `copper_write` log event for the first 512
Copper writes to `BPLxPT`, `BPLxMOD` and `COLORxx`, plus every Copper write to
`DMACON` and `BPLCON0`. Nothing gates it:

- it does not depend on `config.enable_trace` (which nothing reads, see
  [[ISSUE-0003]]);
- the "legacy" path is on whenever no video probe is configured, and with
  `RIGEL_ENABLE_STDLIB_ENV=OFF` it is on unconditionally;
- the budget is a function-local `static unsigned trace_count`, so it is
  shared by every context in the process rather than belonging to one.

With `RIGEL_ENABLE_STDIO_LOG` on and no `log_event_fn` installed, all of it
lands on the host's stderr. A ten-frame test program that sets one colour
register per frame prints a screenful of `[rigel] event=copper_write ...`
before it finishes.

## Impact

Hosts have to install a `log_event_fn` that discards events just to stay
quiet; the AROS m68kemu bridge does this. A host that wants some events and
not these has no way to say so.

The process-wide counter also makes the output of a second context depend on
what the first one did.

## Options

- Gate the Copper trace (and the other always-on events) behind
  `enable_trace`, which would give [[ISSUE-0003]] its consumer.
- Or route it through the existing video-probe knob only, with no "legacy"
  default.
- Either way, move `trace_count` into the context.
