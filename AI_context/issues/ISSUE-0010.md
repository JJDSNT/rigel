---
id: ISSUE-0010
title: "Frames labelled RGBA8888 hold host-endian 0x00RRGGBB"
status: open
priority: medium
type: bug
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - denise
  - video
  - api
  - host-integration
related_files:
  - include/rigel/rigel_config.h
  - src/chipset/denise/palette/color_regs.c
  - src/chipset/denise/output/rgb.h
  - src/chipset/denise/output/rgb.c
---

## What

`rigel_get_frame()` reports `RIGEL_PIXEL_RGBA8888`, but the pixels are host
`rigel_u32` values laid out `0x00RRGGBB`: no alpha, red in bits 16-23. The
palette that feeds the composed frame comes from
`rigel_denise_color_expand_12bit()` in `color_regs.c`:

```c
return (r << 20) | (r << 16) | (g << 12) | (g << 8) | (b << 4) | b;
```

Measured from a host: `COLOR00 = $0F00` reads back as `0x00ff0000`,
`COLOR00 = $000` as `0x00000000`.

The name `RGBA8888` reads as byte order R, G, B, A, which is what a host
passes to a blitter (AROS `WritePixelArray()` with `RECTFMT_RGBA`, SDL
`ABGR8888` on little-endian, and so on). On a little-endian host the bytes in
memory are actually B, G, R, 0.

`src/chipset/denise/output/rgb.h` adds to the confusion: it documents
`0xRRGGBBAA` and implements that in `rgb12_to_rgba32()` and
`rgb_expand_palette()`, but nothing calls either of them.

## Impact

A host has to discover the real layout by experiment and then depend on an
undocumented detail. The m68kemu integration in AROS does exactly that and
pins it with a test (`developer/debug/test/m68kemu_host/test_rigel_exec_irq.cpp`
on `JJDSNT/AROS` `feature/m68kemu-rigel`), so a change here would be caught
there, but every other host is on its own.

The zero alpha also matters to any host that composites rather than copies.

## Options

1. **Document what is there:** rename or alias the enum to something like
   `RIGEL_PIXEL_XRGB8888` ("host u32, 0x00RRGGBB"), fix the comment in
   `rgb.h`, and delete the unused `rgb12_to_rgba32()`/`rgb_expand_palette()`.
   No behaviour change.
2. **Make the data match the name:** produce bytes R, G, B, 0xFF in memory on
   every host. Costs a byte-order decision in the hot path and breaks hosts
   that already adapted.
3. **Offer both** as separate formats and let the host choose, which is where
   [[ISSUE-0002]] (two format fields that can disagree) also points.

Whatever is chosen, the format a frame reports should be the format of its
bytes, and a test should assert one known colour's exact value.

## Notes

Found while connecting Rigel frames to an AROS window: `RECTFMT_BGRA32` is
the correct `WritePixelArray()` format on little-endian x86_64 today. Related:
[[ISSUE-0002]], [[ISSUE-0004]].
