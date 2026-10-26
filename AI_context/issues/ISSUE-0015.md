---
id: ISSUE-0015
title: "A plain CMake build is unoptimized, and the cost of cycle_exact is unmeasured"
status: open
priority: low
type: performance
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - performance
  - build
  - cycle-exact
  - host-integration
related_files:
  - CMakeLists.txt
  - include/rigel/rigel_config.h
  - include/rigel/rigel.h
---

## What

Two measurements from the AROS m68kemu integration, which steps Rigel from
Moira after every CPU instruction (`rigel_step_cpu_cycles()`), running a
one-bitplane 320x256 display with a Copper list and a VERTB interrupt per
frame, `cycle_exact` off, on an i7-8550U:

| Build of `librigel` | Time per PAL frame (CPU + chipset) |
| --- | --- |
| `cmake -S . -B build` (no `CMAKE_BUILD_TYPE`, so no `-O`) | ~25 ms: slower than real time |
| `-DCMAKE_BUILD_TYPE=Release` | ~4.6 ms |
| AROS hosted build (Release, `-O3`, `-mcmodel=large`) | ~5.3 ms |

So an embedder that builds Rigel the obvious way gets a chipset that cannot
keep up with a 50 Hz display, and has to discover that the build type is the
cause. Nothing in `CMakeLists.txt` defaults it.

## Questions

1. **Default build type:** should `CMakeLists.txt` set
   `CMAKE_BUILD_TYPE=Release` when the caller leaves it empty (the common
   CMake idiom), so a plain build is usable for real-time hosts?
2. **Cost of `cycle_exact`:** `rigel_config_t.cycle_exact` /
   `rigel_set_cycle_exact()` enables the hardware-faithful cost model. Its
   performance cost per frame is not documented or measured. A host deciding
   whether it can afford it needs a number, ideally from a benchmark in the
   test suite for a few representative loads (idle display, Copper-heavy,
   Blitter-heavy) with the mode off and on.
3. **Per-instruction stepping:** hosts that step after every instruction pay
   the step overhead roughly once per 4-8 colour clocks. Whether batching
   (stepping to `rigel_get_next_observable_deadline()`) is worth it depends
   on [[ISSUE-0009]] item 1, since that deadline never exceeds a scanline.

## Notes

With Release builds the integration runs the test display at a steady
50 Hz with ~14 ms per frame to spare, so this is not blocking; it is
recorded so the numbers are not rediscovered. Related: [[ISSUE-0006]]
(CCK cost on the Pi), [[ISSUE-0009]].
