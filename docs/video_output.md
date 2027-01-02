# Video Output

## Responsibility split

**Rigel produces correct classic video.** The host presents video.

```
Rigel / chipset:                  Host:
  bitplane DMA fetch                Rigel pixels → framebuffer
  BPLCONx (mode, resolution)        scale, aspect ratio
  dual playfield                    real vsync
  HAM / EHB                         RGB565 / RGBA8888 for hardware
  sprites (priority, collision)     overlay / debug UI
  palette (COLOR00–COLOR31)
  raster output line by line
  optional SIMD buffer helpers
```

Planar→chunky is not a format conversion — it is the materialisation of what
Denise actually does during the DMA slot sequence. This logic belongs to the
chipset.

## Implemented API

### Full frame — `rigel_get_frame`

```c
typedef struct rigel_frame {
    rigel_u32       width;       /* visible pixels per row */
    rigel_u32       height;      /* visible rows */
    rigel_u32       pitch;       /* bytes between row starts (use for pointer arithmetic) */
    rigel_u64       frame_count; /* monotone counter — detect dropped frames */
    rigel_pixel_format_t format; /* RGBA8888 or RGB565 */
    const void      *pixels;     /* first visible pixel in `format` */
} rigel_frame_t;

bool rigel_get_frame(const RigelContext *ctx, rigel_frame_t *frame);
```

Call after `RIGEL_EVENT_FRAME_READY`. `pixels` points into Denise's internal
frame buffer (312 lines × 1024 pixels) and is valid until the next `rigel_step`
that advances past the start of the next frame.

`width` and `height` are the visible region as derived from `DIWSTRT`/`DIWSTOP`.
`pitch` is the full internal buffer stride, not `width * bytes_per_pixel`.
For RGBA8888 it is `1024 * sizeof(uint32_t)`; for RGB565 it is
`1024 * sizeof(uint16_t)`. Use `pitch` to advance rows.

Use `rigel_denise_get_video_desc()` to obtain the visible region offsets if
needed for precise placement.

### Raster frame with its borders — `rigel_get_raster_frame`

```c
bool rigel_get_raster_frame(const RigelContext *ctx, rigel_frame_t *frame);
```

The same completed frame as a monitor shows it: always the same lines and
columns, borders included, whatever the program does with `DIWSTRT`/`DIWSTOP`.
A host that shows this frame needs no placement arithmetic, and a program that
moves or reopens the display window during the frame keeps every part of the
picture where it belongs.

- Always `RIGEL_PIXEL_RGBA8888`, whatever format `rigel_create` was given.
- Always high resolution pixels: 768 per row, a low resolution line has each
  pixel twice. Column 0 is low resolution position 96.
- Row 0 is raster line 26. A PAL frame has 286 rows; `height` is the line
  count of the frame minus 26.
- `pitch` is `768 * sizeof(uint32_t)`.
- `flags` and `delta` are those of `rigel_get_frame`: bit n of `dirty_lines`
  is raster line n, which is row n - 26 here.

This frame has two buffers of its own in the context, about 1.7 MB, and every
finished line is copied into one of them. `RIGEL_ENABLE_RASTER_FRAME` says
whether Rigel is built with it. Without it the buffers and the copies are gone
and `rigel_get_raster_frame` returns `false`.

- A hosted CMake build has it, unless `-DRIGEL_ENABLE_RASTER_FRAME=OFF`.
- The bare-metal CMake build (`-DRIGEL_ENABLE_STDIO_LOG=OFF`) does not, unless
  `-DRIGEL_ENABLE_RASTER_FRAME=ON`. The default is chosen when the build
  directory is first configured.
- A host that compiles the sources itself has it, unless it defines
  `RIGEL_ENABLE_RASTER_FRAME=0`.

The display window is followed line by line. The vertical part is a flip-flop:
it opens on the line that equals the start, closes on the line that equals the
stop, and every frame starts outside. On OCS, and on ECS until `DIWHIGH` is
written, the ninth bit of the last line is the opposite of the eighth, so `$2C`
is line 300 and `$F4` is line 244; a stop the beam never reaches leaves the
window open to the end of the frame. The horizontal part is a flip-flop too,
taken once per line from the registers as they are when the line ends. A line
begins at column 2 and ends at column `$1C7`: a stop past it never closes the
window, and the lines after it are open from their left edge until a stop is
reached; a start outside those columns does not open it. Outside the window
the planes are not drawn: there is only the border. Sprites are gated the same
way; letting them into the border (BRDSPRT) belongs to AGA, which Rigel does
not model.

### Per-scanline — `rigel_denise_get_current_scanline`

```c
bool rigel_denise_get_current_scanline(const RigelContext *ctx,
                                       rigel_denise_scanline_t *scanline);
```

Returns the scanline currently being assembled. Useful for headless testing and
for hosts that want to observe copper-driven mid-frame effects as they happen.
The `pixels_rgba` pointer inside the returned struct is valid only until the
next `rigel_step`.

The compositor is called once per `rigel_step`:
- on leaving a visible scanline (line-exit): `compose_line()` runs
- on entering a visible scanline from a non-visible one (line-enter): fills background

This handles the case where a single `rigel_step` crosses multiple raster lines.

## Implemented metadata

Dirty line tracking and frame flags are implemented in `rigel_frame_t`.

`delta.dirty_lines[]` marks composed raster lines. Each bit maps to a raster
line; `dirty_lines[5]` covers the 312-line PAL frame. `full_redraw` is set when
global video state changes, such as palette, mode, scroll or display-window
register writes.

`flags` currently reports:

```c
RIGEL_FRAME_HAM
RIGEL_FRAME_DUAL_PLAYFIELD
RIGEL_FRAME_SPRITES_ACTIVE
RIGEL_FRAME_COPPER_ACTIVE
RIGEL_FRAME_INTERLACE_ODD
RIGEL_FRAME_INTERLACE_EVEN
```

`RIGEL_FRAME_COPPER_ACTIVE` is set when the Copper executes at least one MOVE
during the completed frame. The interlace bits identify the completed field when
BPLCON0 LACE is active.

## Future extensions

**Pixel formats** — `RIGEL_PIXEL_RGBA8888` is the default and
`RIGEL_PIXEL_RGB565` is available via `rigel_config_t.pixel_format`.
`RIGEL_PIXEL_INDEXED_8BIT` remains future work because it needs Denise to retain
post-priority, pre-palette chunky indices during composition.

### Zero-copy write target

Hosts that own a framebuffer can provide it at `rigel_create` time:

```c
static uint16_t framebuffer[HEIGHT][WIDTH];

rigel_config_t cfg = {0};
cfg.pixel_format = RIGEL_PIXEL_RGB565;
cfg.framebuffer.pixels = framebuffer;
cfg.framebuffer.width = WIDTH;
cfg.framebuffer.height = HEIGHT;
cfg.framebuffer.pitch = WIDTH * sizeof(uint16_t);
cfg.framebuffer.format = RIGEL_PIXEL_RGB565;
cfg.framebuffer.little_endian = true;
```

When configured, Denise writes each completed visible scanline directly into
that target using the target pitch. RGB565 is carried through the Denise output
pipeline with a cached RGB565 scanline/palette path, so a RGB565 write target
does not need to reconvert the completed RGBA frame. RGB565 uses:

```c
rgb565 = ((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3);
```

With `little_endian = true`, the two bytes are stored in little-endian order.
This matches SDL's `SDL_PIXELFORMAT_RGB565` on little-endian hosts and simple
bare-metal `uint16_t *` framebuffers. The internal double-buffered frame remains
available through `rigel_get_frame()`.

When `RIGEL_ENABLE_SIMD=ON`, internal fill/copy helpers can accelerate scanline
background initialisation and RGB565 target copies. Unsupported architectures
and `RIGEL_ENABLE_SIMD=OFF` use the scalar fallback with identical output.

`libamivideo` was evaluated for this layer. It is useful as a standalone
planar/palette conversion reference, but Rigel already performs Denise
composition internally; framebuffer format conversion is kept local to avoid
coupling the chipset core to a viewport conversion adapter. It is therefore not
vendored by this repository.

**Write target** — zero-copy path for PiStorm/Pi streaming where the host
supplies a framebuffer pointer at config time.

## What does not belong in Rigel

```c
rigel_planar_to_chunky_for_sdl()   /* no */
rigel_scale_2x()                   /* no */
rigel_apply_scanline_filter()      /* no */
```

Any function that mentions the target host belongs in the host.
