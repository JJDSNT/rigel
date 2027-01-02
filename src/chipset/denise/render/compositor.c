#include "denise/render/compositor.h"

#include <stdint.h>

#include "denise/output/framebuffer.h"
#include "denise/output/planar.h"
#include "denise/render/dualpf.h"
#include "denise/render/ehb.h"
#include "denise/render/ham.h"
#include "denise/sprites/collisions.h"
#include "denise/sprites/sprites.h"
#include "denise/video/display_window.h"
#include "debug/log.h"
#include "rigel/rigel_denise_types.h"
#include "simd/rigel_simd.h"

#if RIGEL_ENABLE_STDLIB_ENV
#include <stdio.h>
#include <stdlib.h>

static bool compositor_sprite_trace_enabled(void)
{
    static int enabled = -1;

    if (enabled < 0) {
        const char *env = getenv("RIGEL_SPRITE_DMA_TRACE");
        enabled = (env != NULL && env[0] != '\0' && env[0] != '0') ? 1 : 0;
    }

    return enabled != 0;
}
#endif

static rigel_u16 rgb32_to_rgb565(rigel_u32 rgb)
{
    rigel_u32 r = (rgb >> 16) & 0xffu;
    rigel_u32 g = (rgb >> 8) & 0xffu;
    rigel_u32 b = rgb & 0xffu;

    return (rigel_u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void clear_scanline_to_border(RigelDenise *denise)
{
    rigel_denise_output_state_t *output = &denise->output;
    rigel_u32 scanline_count = RIGEL_DENISE_MAX_SCANLINE_PIXELS;
    rigel_u16 y = output->beam_vpos;

    rigel_simd_fill_u32(output->scanline_rgba, denise->palette.rgb32[0], scanline_count);
    rigel_simd_fill_u16(output->scanline_rgb565, denise->palette.rgb565[0], scanline_count);
    output->scanline_dirty = true;
    output->line_hires = false;
    if (y < RIGEL_DENISE_MAX_LINES) {
        output->pending_dirty[y / 64u] |= (rigel_u64)1u << (y % 64u);
    }
}

static void compose_line(RigelDenise *denise)
{
    rigel_denise_output_state_t *output = &denise->output;
    const rigel_u32 *palette = denise->palette.rgb32;
    const rigel_u16 *palette565 = denise->palette.rgb565;
    rigel_u16 line_bplcon0 = output->line_bplcon_valid
        ? output->line_bplcon0
        : denise->regs.bplcon0;
    rigel_u16 line_bplcon1 = output->line_bplcon_valid
        ? output->line_bplcon1
        : denise->regs.bplcon1;
    rigel_u16 bplcon2 = output->line_bplcon_valid
        ? output->line_bplcon2
        : denise->regs.bplcon2;
    unsigned depth    = (line_bplcon0 >> 12) & 0x7u;
    bool is_ham  = (line_bplcon0 & 0x0800u) != 0u;
    bool is_dual = (line_bplcon0 & 0x0400u) != 0u;
    bool is_hires = (line_bplcon0 & 0x8000u) != 0u;
    bool is_ehb  = !is_ham && !is_dual && depth == 6u && !(bplcon2 & 0x0040u);
    unsigned scroll  = line_bplcon1 & 0x0Fu;
    unsigned scroll_pf1 = line_bplcon1 & 0x0Fu;
    unsigned scroll_pf2 = (line_bplcon1 >> 4) & 0x0Fu;
    unsigned pf1p    = bplcon2 & 0x7u;
    unsigned pf2p    = (bplcon2 >> 3) & 0x7u;
    bool pf2_over_pf1 = (bplcon2 & 0x0040u) != 0u;
    /* Absolute lores position of word 0 pixel 0.
     * line_ddfstrt is the raw HPOS (DDFSTRT*2).  The fetch→shifter pipeline
     * delays first output by 8.5 CCK in lores and 4.5 CCK in hires (HRM:
     * DDFSTRT = DIWSTRT_H/2 - 8.5 lores / - 4.5 hires for flush alignment),
     * i.e. 17 or 9 lores HPOS units after DDFSTRT.  BPLCON1 delays shift the
     * playfield further right, in lores-pixel steps. */
    unsigned pipeline_lead = is_hires ? 9u : 17u;
    /* Planes are drawn on this line only under these conditions. */
    bool planes_drawn = output->visible_scanline && output->line_in_window &&
                        depth > 0u && depth <= 6u && output->plane_word_count > 0u;
    /* The pixels of this line. A line without planes inside a high resolution
     * frame has only border and sprites on it, and the sprites are drawn in
     * the pixels of the frame (sprite_hscale): the whole line is in those
     * pixels then, the window and the collisions as well. */
    bool line_wide = is_hires || (!planes_drawn && denise->video.width > 512u);
    unsigned hscale = line_wide ? 2u : 1u;
    unsigned sprite_hscale = (denise->video.width > 512u || is_hires) ? 2u : 1u;
    unsigned line_ddfstrt = output->line_bplcon_valid
        ? output->line_ddfstrt_lores
        : output->ddfstrt_lores;
    unsigned ddf0 = (line_ddfstrt + pipeline_lead) * hscale;
    /* The window of this line, as the registers have it now that the line is
     * over: a program may move it from one line to the next. */
    rigel_denise_window_t window = rigel_denise_display_window_now(denise);
    rigel_u16 x_start;
    rigel_u16 x_stop  = (rigel_u16)(window.hstop * hscale);     /* exclusive */
#if RIGEL_ENABLE_STDLIB_ENV
    unsigned display_words = (denise->video.width + 15u) / 16u;
#endif
    rigel_u16 w, px;
    rigel_u32 scanline_count;

    /* Per-pixel arrays indexed by absolute lores position [0..1023]. */
    uint8_t pf_color[RIGEL_DENISE_MAX_SCANLINE_PIXELS];
    uint8_t pf_prio[RIGEL_DENISE_MAX_SCANLINE_PIXELS];
    uint8_t pf_active[RIGEL_DENISE_MAX_SCANLINE_PIXELS];
    uint8_t spr_active[RIGEL_DENISE_MAX_SCANLINE_PIXELS];

    /* The line before left the window open: it has no left edge here. */
    if (output->line_starts_open)
        window.hstart = 0u;
    x_start = (rigel_u16)(window.hstart * hscale);

    /* Sprites render independently of the DIW; don't early-out based on
     * visible_scanline — the bitplane block below is guarded separately. */
    if (output->scanline_width == 0) return;

    {
        static unsigned trace_count = 0u;
        rigel_u16 nonzero = 0u;
        rigel_u16 y = output->beam_vpos;
        unsigned p;
        unsigned wi;

        for (p = 0u; p < depth && p < 6u; ++p) {
            for (wi = 0u; wi < output->plane_word_count; ++wi) {
                if (output->plane_words[p][wi] != 0u) {
                    nonzero |= (rigel_u16)(1u << p);
                    break;
                }
            }
        }

        if ((denise->regs.diwstrt == 0x0581u ||
             denise->regs.diwstrt == 0x2c81u) &&
            output->ddfstrt_lores != 0u &&
            (output->plane_word_count > 0u ||
             (trace_count < 360u &&
              (depth > 0u || (y >= 40u && y <= 48u) ||
               (y >= 240u && y <= 246u))))) {
            rigel_log_event_t event = {
                RIGEL_LOG_EVENT_COMPOSE,
                "compose",
                {
                    (rigel_u32)(output->frame_counter & 0xffffffffu),
                    (rigel_u32)(output->frame_counter >> 32),
                    y,
                    depth,
                    output->plane_word_count,
                    nonzero,
                    line_bplcon0,
                    output->ddfstrt_lores,
                    x_start,
                    x_stop,
                    (output->plane_word_count > 0u) ? output->plane_words[0][0] : 0u,
                    (output->plane_word_count > 0u) ? output->plane_words[1][0] : 0u
                },
                12u
            };
            rigel_log_event(&event);
            if (trace_count < 1000u)
                trace_count++;
        }
    }

#if RIGEL_ENABLE_STDLIB_ENV
    {
        const char *ct = getenv("RIGEL_COMPOSE_TRACE_FRAME");
        if (ct != NULL &&
            (rigel_u32)strtoul(ct, NULL, 0) ==
                (rigel_u32)(output->frame_counter & 0xffffffffu) &&
            output->plane_word_count > 0u) {
            unsigned first_nz = 0xffffu, last_nz = 0u, p2, wi2;
            for (wi2 = 0u; wi2 < output->plane_word_count; ++wi2) {
                for (p2 = 0u; p2 < depth && p2 < 6u; ++p2) {
                    if (output->plane_words[p2][wi2] != 0u) {
                        if (wi2 < first_nz) first_nz = wi2;
                        if (wi2 > last_nz) last_nz = wi2;
                        break;
                    }
                }
            }
            {
                const char *cy = getenv("RIGEL_COMPOSE_TRACE_Y");
                if (cy != NULL &&
                    (unsigned)strtoul(cy, NULL, 0) == output->beam_vpos) {
                    for (p2 = 0u; p2 < depth && p2 < 6u; ++p2) {
                        fprintf(stderr, "[WORDS] y=%u p=%u:",
                                (unsigned)output->beam_vpos, p2);
                        for (wi2 = 0u; wi2 < output->plane_word_count; ++wi2)
                            fprintf(stderr, " %04x", output->plane_words[p2][wi2]);
                        fprintf(stderr, "\n");
                    }
                }
            }
            fprintf(stderr,
                    "[COMPOSE] y=%u ddf0=%u xs=%u xe=%u scroll=%u/%u wc=%u "
                    "dispw=%u nz=%u..%u con0=%04x con1=%04x hires=%d\n",
                    (unsigned)output->beam_vpos, ddf0,
                    (unsigned)x_start, (unsigned)x_stop,
                    scroll_pf1, scroll_pf2,
                    (unsigned)output->plane_word_count, display_words,
                    first_nz, last_nz,
                    (unsigned)line_bplcon0, (unsigned)line_bplcon1,
                    is_hires ? 1 : 0);
        }
    }
#endif

    scanline_count = RIGEL_DENISE_MAX_SCANLINE_PIXELS;
    output->line_hires = line_wide;

    /* Initialise the full raster line.  Outside the DIW there is only the
     * border, so those pixels must still start from COLOR00 and transparent PF
     * state instead of retaining the previous composed line. */
    rigel_simd_fill_u32(output->scanline_rgba, palette[0], scanline_count);
    rigel_simd_fill_u16(output->scanline_rgb565, palette565[0], scanline_count);
    rigel_simd_zero_u8(pf_color, scanline_count);
    /* A single playfield obeys the bits of playfield 2 (HRM, "Setting the
     * Priority Control Register"). */
    rigel_simd_fill_u8(pf_prio, (rigel_u8)(is_dual ? pf1p : pf2p), scanline_count);
    rigel_simd_zero_u8(pf_active, scanline_count);
    rigel_simd_zero_u8(spr_active, scanline_count);

    if (planes_drawn) {
        if (is_ham) {
            /* HAM6: each pixel depends on the previous; state advances even
             * for pixels outside the visible window (scroll, right clip). */
            rigel_u32 prev_rgb = palette[0];
            for (w = 0; w < output->plane_word_count; w++) {
                rigel_u16 block_words[6];
                uint8_t   pixels_chunky[16];
                unsigned  p;
                for (p = 0; p < 6; p++)
                    block_words[p] = (p < depth) ? output->plane_words[p][w] : 0u;
                planar_to_chunky(block_words, depth, pixels_chunky);
                for (px = 0; px < 16; px++) {
                    int screen_x = (int)(ddf0 + w * 16u + px + scroll * hscale);
                    prev_rgb = ham6_decode_pixel(pixels_chunky[px], prev_rgb, palette);
                    if (screen_x < (int)x_start ||
                        screen_x >= (int)x_stop ||
                        (unsigned)screen_x >= RIGEL_DENISE_MAX_SCANLINE_PIXELS)
                        continue;
                    output->scanline_rgba[(unsigned)screen_x] = prev_rgb;
                    output->scanline_rgb565[(unsigned)screen_x] = rgb32_to_rgb565(prev_rgb);
                    pf_color[(unsigned)screen_x]  = 0xFFu; /* opaque sentinel */
                    pf_active[(unsigned)screen_x] = 1u;
                }
            }
        } else if (is_dual) {
            /* Dual playfield: odd planes → PF1 (colors 1–7),
             *                 even planes → PF2 (colors 9–15). */
            for (w = 0; w < output->plane_word_count; w++) {
                rigel_u16 block_words[6];
                uint8_t   pixels_chunky[16];
                unsigned  p;
                for (p = 0; p < 6; p++)
                    block_words[p] = (p < depth) ? output->plane_words[p][w] : 0u;
                planar_to_chunky(block_words, depth, pixels_chunky);
                for (px = 0; px < 16; px++) {
                    dualpf_result_t dpf;
                    dpf = dualpf_decode(pixels_chunky[px]);

                    if (dpf.pf1_index) {
                        int screen_x = (int)(ddf0 + w * 16u + px + scroll_pf1 * hscale);
                        if (screen_x >= (int)x_start &&
                            screen_x < (int)x_stop &&
                            (unsigned)screen_x < RIGEL_DENISE_MAX_SCANLINE_PIXELS) {
                            unsigned dst = (unsigned)screen_x;
                            if (pf_active[dst] == 0u ||
                                ((pf_active[dst] & 2u) != 0u && !pf2_over_pf1)) {
                                pf_color[dst] = dpf.pf1_index;
                                pf_prio[dst] = (uint8_t)pf1p;
                                output->scanline_rgba[dst] = palette[dpf.pf1_index];
                                output->scanline_rgb565[dst] = palette565[dpf.pf1_index];
                            }
                            pf_active[dst] |= 1u;
                        }
                    }

                    if (dpf.pf2_index) {
                        int screen_x = (int)(ddf0 + w * 16u + px + scroll_pf2 * hscale);
                        if (screen_x >= (int)x_start &&
                            screen_x < (int)x_stop &&
                            (unsigned)screen_x < RIGEL_DENISE_MAX_SCANLINE_PIXELS) {
                            unsigned dst = (unsigned)screen_x;
                            if (pf_active[dst] == 0u ||
                                ((pf_active[dst] & 1u) != 0u && pf2_over_pf1)) {
                                pf_color[dst] = dpf.pf2_index;
                                pf_prio[dst] = (uint8_t)pf2p;
                                output->scanline_rgba[dst] = palette[dpf.pf2_index];
                                output->scanline_rgb565[dst] = palette565[dpf.pf2_index];
                            }
                            pf_active[dst] |= 2u;
                        }
                    }
                }
            }
        } else {
            /* Normal single playfield (includes EHB with 6 planes). */
            if (scroll_pf1 == scroll_pf2) {
                for (w = 0; w < output->plane_word_count; w++) {
                    rigel_u16 block_words[6];
                    uint8_t   pixels_chunky[16];
                    unsigned  p;
                    for (p = 0; p < 6; p++)
                        block_words[p] = (p < depth) ? output->plane_words[p][w] : 0u;
                    planar_to_chunky(block_words, depth, pixels_chunky);
                    for (px = 0; px < 16; px++) {
                        int screen_x = (int)(ddf0 + w * 16u + px + scroll * hscale);
                        uint8_t ci;
                        if (screen_x < (int)x_start ||
                            screen_x >= (int)x_stop ||
                            (unsigned)screen_x >= RIGEL_DENISE_MAX_SCANLINE_PIXELS)
                            continue;
                        ci = is_ehb
                            ? (pixels_chunky[px] & 0x3Fu)
                            : (pixels_chunky[px] & 0x1Fu);
                        pf_color[(unsigned)screen_x]  = ci;
                        pf_active[(unsigned)screen_x] = (ci != 0) ? 1u : 0u;
                        if (is_ehb) {
                            rigel_u32 color = ehb_resolve_color(ci, palette);
                            output->scanline_rgba[(unsigned)screen_x] = color;
                            output->scanline_rgb565[(unsigned)screen_x] = rgb32_to_rgb565(color);
                        } else {
                            output->scanline_rgba[(unsigned)screen_x] = palette[ci];
                            output->scanline_rgb565[(unsigned)screen_x] = palette565[ci];
                        }
                    }
                }
            } else {
                unsigned span = output->plane_word_count * 16u;
                int min_x = (int)ddf0;
                int max_x = (int)(ddf0 + span + 15u * hscale);
                int screen_x;

                if (min_x < (int)x_start)
                    min_x = (int)x_start;
                if (max_x > (int)x_stop)
                    max_x = (int)x_stop;
                if (min_x < 0)
                    min_x = 0;
                if (max_x > (int)RIGEL_DENISE_MAX_SCANLINE_PIXELS)
                    max_x = (int)RIGEL_DENISE_MAX_SCANLINE_PIXELS;

                for (screen_x = min_x; screen_x < max_x; ++screen_x) {
                    uint8_t ci = 0u;
                    unsigned p;

                    for (p = 0u; p < depth && p < 6u; ++p) {
                        unsigned plane_scroll = ((p & 1u) == 0u) ? scroll_pf1 : scroll_pf2;
                        int src_x = screen_x - (int)(plane_scroll * hscale) - (int)ddf0;
                        unsigned widx;
                        unsigned bit;

                        if (src_x < 0 || src_x >= (int)span)
                            continue;

                        widx = (unsigned)src_x / 16u;
                        bit = (unsigned)src_x & 15u;
                        if ((output->plane_words[p][widx] >> (15u - bit)) & 1u) {
                            ci |= (uint8_t)(1u << p);
                        }
                    }

                    ci = is_ehb ? (ci & 0x3Fu) : (ci & 0x1Fu);
                    pf_color[(unsigned)screen_x]  = ci;
                    pf_active[(unsigned)screen_x] = (ci != 0) ? 1u : 0u;
                    if (is_ehb) {
                        rigel_u32 color = ehb_resolve_color(ci, palette);
                        output->scanline_rgba[(unsigned)screen_x] = color;
                        output->scanline_rgb565[(unsigned)screen_x] = rgb32_to_rgb565(color);
                    } else {
                        output->scanline_rgba[(unsigned)screen_x] = palette[ci];
                        output->scanline_rgb565[(unsigned)screen_x] = palette565[ci];
                    }
                }
            }
        }
    }

    /* Sprite overlay — iterate 7→0 so lower-numbered (higher-priority) sprites
     * overwrite higher-numbered ones when they share a pixel.
     * Sprites use absolute lores positions matching the bitplane coordinate system.
     * A sprite pair p beats PFx when the PF pixel is transparent or pair+PFxP < 4. */
    {
        unsigned spr;
        rigel_u16 y = output->beam_vpos;
        /* The window gates sprites as it gates the planes: outside it there is
         * only the border. Letting them through (BRDSPRT) belongs to AGA,
         * which is not modelled here. */
        for (spr = DENISE_SPRITE_COUNT; spr-- > 0; ) {
            const denise_sprite_t *sp = &denise->sprites.sp[spr];
            unsigned pair = spr / 2u;
            bool is_odd          = (spr & 1u) != 0u;
            bool attached_odd    = is_odd  && denise_sprite_is_attached(&denise->sprites, spr);
            bool attached_even   = !is_odd && denise_sprite_is_attached(&denise->sprites, spr + 1u);
            rigel_u16 vstart;
            rigel_u16 vstop;
            rigel_u16 hstart;
            unsigned px_idx;

            if (attached_odd) continue;
            if (!sp->armed) continue;
            vstart = denise_sprite_vstart(sp);
            vstop = denise_sprite_vstop(sp);
            if (vstop <= vstart)
                vstop = (rigel_u16)(vstop + 256u);
            if (y < vstart || y >= vstop)
                continue;

            hstart = denise_sprite_hstart(sp);
            for (px_idx = 0; px_idx < 16u; px_idx++) {
                rigel_u16 amiga_x = (rigel_u16)(hstart + px_idx);
                rigel_u16 scan_px = (rigel_u16)((hstart + px_idx) * sprite_hscale);
                unsigned repeat;
                uint8_t pix;
                rigel_u32 color;
                if (!output->line_in_window || amiga_x < window.hstart || amiga_x >= window.hstop)
                    continue;
                if (attached_even) {
                    pix = denise_sprite_attached_pixel(&denise->sprites, spr, amiga_x);
                    if (pix == 0) continue;
                    color = palette[pix];
                } else {
                    pix = denise_sprite_pixel(&denise->sprites, spr, amiga_x);
                    if (pix == 0) continue;
                    color = palette[(16u + pair * 4u + pix) & 31u];
                }
#if RIGEL_ENABLE_STDLIB_ENV
                if (spr == 0u && compositor_sprite_trace_enabled()) {
                    static unsigned dbg_count = 0;
                    if (dbg_count < 2000000) {
                        dbg_count++;
                        fprintf(stderr,
                                "[SPRITE0-PIXEL] y=%u amiga_x=%u scan_px=%u pix=%u\n",
                                (unsigned)y, (unsigned)amiga_x, (unsigned)scan_px,
                                (unsigned)pix);
                    }
                }
#endif
                for (repeat = 0; repeat < sprite_hscale; ++repeat) {
                    rigel_u16 dst_px = (rigel_u16)(scan_px + repeat);
#if RIGEL_ENABLE_STDLIB_ENV
                    if (spr == 0u && compositor_sprite_trace_enabled()) {
                        static unsigned dbg_count2 = 0;
                        if (dbg_count2 < 2000000) {
                            dbg_count2++;
                            fprintf(stderr,
                                    "[SPRITE0-WRITE] frame=%llu y=%u hstart=%u vstart=%u vstop=%u"
                                    " dst_px=%u x_start=%u x_stop=%u"
                                    " cropped=%d pf_color=%u pair=%u pf_prio=%u drawn=%d\n",
                                    (unsigned long long)output->frame_counter,
                                    (unsigned)y, (unsigned)hstart,
                                    (unsigned)vstart, (unsigned)vstop,
                                    (unsigned)dst_px,
                                    (unsigned)x_start, (unsigned)x_stop,
                                    (dst_px >= RIGEL_DENISE_MAX_SCANLINE_PIXELS) ? 1 : 0,
                                    (dst_px < RIGEL_DENISE_MAX_SCANLINE_PIXELS)
                                        ? (unsigned)pf_color[dst_px] : 0u,
                                    (unsigned)pair,
                                    (dst_px < RIGEL_DENISE_MAX_SCANLINE_PIXELS)
                                        ? (unsigned)pf_prio[dst_px] : 0u,
                                    (dst_px < RIGEL_DENISE_MAX_SCANLINE_PIXELS &&
                                     (pf_color[dst_px] == 0 || pair < pf_prio[dst_px])) ? 1 : 0);
                        }
                    }
#endif
                    if (dst_px >= RIGEL_DENISE_MAX_SCANLINE_PIXELS)
                        break;
                    spr_active[dst_px] |= (uint8_t)(1u << spr);

                    if (pf_color[dst_px] == 0 || pair < pf_prio[dst_px]) {
                        output->scanline_rgba[dst_px] = color;
                        output->scanline_rgb565[dst_px] = rgb32_to_rgb565(color);
                    }
                }
            }
        }
    }

    /* Collision detection — per-pixel over the visible window. */
    if (denise->coll.clxcon != 0) {
        unsigned cx;
        for (cx = x_start; cx < x_stop && cx < RIGEL_DENISE_MAX_SCANLINE_PIXELS; cx++) {
            if (spr_active[cx] == 0 && pf_active[cx] < 2u) continue;
            collision_check_pixel(&denise->coll, spr_active[cx],
                                  (pf_active[cx] & 1u) != 0,
                                  (pf_active[cx] & 2u) != 0);
        }
    }

    output->scanline_dirty = true;

    /* Accumulate frame-level flags and mark this raster line dirty. */
    if (is_ham)  output->pending_flags |= (rigel_u32)RIGEL_FRAME_HAM;
    if (is_dual) output->pending_flags |= (rigel_u32)RIGEL_FRAME_DUAL_PLAYFIELD;
    {
        unsigned spr;
        for (spr = 0; spr < DENISE_SPRITE_COUNT; spr++) {
            if (denise->sprites.sp[spr].armed) {
                output->pending_flags |= (rigel_u32)RIGEL_FRAME_SPRITES_ACTIVE;
                break;
            }
        }
    }
    {
        rigel_u16 y = output->beam_vpos;
        if (y < RIGEL_DENISE_MAX_LINES)
            output->pending_dirty[y / 64u] |= (rigel_u64)1u << (y % 64u);
    }
}

void rigel_denise_compositor_tick(RigelDenise *denise, const beam_state_t *beam, rigel_u32 cycles)
{
    bool line_changed;
    bool was_visible;

    (void)cycles;

    if (denise == NULL || beam == NULL) {
        return;
    }

    line_changed = (denise->output.beam_vpos != beam->vpos) ||
                   (denise->output.frame_counter != beam->frame_count);
    was_visible = denise->output.visible_scanline;

    if (line_changed) {
        denise->output.line_in_window =
            rigel_denise_display_window_line(denise, denise->output.beam_vpos);
    }

    if (line_changed && was_visible) {
        compose_line(denise);
    } else if (line_changed) {
        clear_scanline_to_border(denise);
    }

    rigel_denise_framebuffer_sync_from_beam(denise, beam);

    if (line_changed && !was_visible && denise->output.visible_scanline) {
        compose_line(denise);
    }

    denise->output.last_rgb = denise->palette.rgb32[denise->debug.last_color_index & 31u];
}
