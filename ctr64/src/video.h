#pragma once

/* Presentation helpers shared by the emulator and the GPU test: one vertex format, one shader,
 * and the 240x400 portrait screen target that is transferred to the top LCD. */

#include <3ds.h>
#include <stdbool.h>

#include "pica/pica.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y, z;
    u8 r, g, b, a;
    float u, v;
} VideoVertex;

typedef struct {
    VideoVertex *v;
    int n, cap;
} VideoBatch;

bool video_init(void);
void video_exit(void);
void video_set_game_screen(bool bottom);
bool video_wide_supported(void);
void video_set_wide(bool wide);
bool video_is_wide(void);
bool video_3d_supported(void);
void video_set_3d(bool on);
bool video_is_3d(void);
float video_3d_slider(void);
unsigned video_width(void);
gfxScreen_t video_lcd(void);
int ctr64_bottom_game_applied(void);

shaderProgram_s *video_program(void);
/* The parsed shader library: DVLE[0] = basic.v.pica, DVLE[1] = gfx.v.pica (GLideN64 backend). */
DVLB_s *video_shader_library(void);
int video_projection_uniform(void);
const PicaTarget *video_screen(void);
const PicaTarget *video_screen_r(void);

/* Binds the standard program and vertex layout with the given projection. */
void video_use_program(const float proj[4][4]);

bool video_batch_begin(VideoBatch *b, int cap);
void video_batch_vertex(VideoBatch *b, float x, float y, u32 rgb, float u, float v);
/* Quad as two triangles; colors are top-left, top-right, bottom-left, bottom-right. */
void video_batch_quad4(VideoBatch *b, float x0, float y0, float x1, float y1, u32 tl, u32 tr, u32 bl,
                       u32 br, float u0, float v0, float u1, float v1);
void video_batch_quad(VideoBatch *b, float x0, float y0, float x1, float y1, u32 rgb);
void video_batch_draw(VideoBatch *b);

/* Clears the screen target and draws `tex` (w x h used of a tw x th tiled texture) 4:3 centered.
 * `top_is_t0`: true when image row 0 is stored at texture row 0 (CPU uploads), false for
 * render targets (row 0 is the bottom). */
void video_draw_to_screen(const void *tex, u16 tw, u16 th, GPU_TEXCOLOR fmt, u16 w, u16 h,
                          bool top_is_t0, bool linear);

/* Like video_draw_to_screen, but stretched over the whole 400x240 screen (the caller already
 * laid out the image, e.g. GLideN64's window buffer). */
void video_clear_draw(const PicaTarget *t, u32 rgba); /* a color target cleared by a quad (FCRAM) */
void video_draw_fullscreen(const void *tex, u16 tw, u16 th, GPU_TEXCOLOR fmt, u16 w, u16 h,
                           bool top_is_t0, bool linear);
void video_draw_fullscreen_target(const PicaTarget *dst, const void *tex, u16 tw, u16 th, GPU_TEXCOLOR fmt,
                                  u16 w, u16 h, bool top_is_t0, bool linear);

/* the side borders (border.h) over the bars of a 400x240 or 800x240 picture in t, when there are any */
void video_draw_borders(const PicaTarget *t);
/* GPU scanline overlay (level: 0=off, 1=light 25%, 2=strong 50%) over the game area in t */
void video_draw_scanlines(const PicaTarget *t, int level);

void video_present(void);
void video_present_stereo(const PicaTarget *left, const PicaTarget *right);
void video_preview_rotated(const void *tex, u16 tw, u16 th, unsigned source_x, unsigned source_width, unsigned destination_width);
/* the frame ends with this 240x400 target (already the way round the LCD is) instead of the screen */
void video_present_target(const PicaTarget *t);

/* start-up check: can the GPU sample non-power-of-two widths (frame buffer textures) */
void video_npot_selftest(void);
extern bool video_npot_ok;
extern bool video_npot_h_ok; /* heights: multiples of 8 sample fine (shadow copies keep exact rows) */
extern char video_npot_report[96];

#ifdef __cplusplus
}
#endif
