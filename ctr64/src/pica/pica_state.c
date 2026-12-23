#include <stdio.h>
#include "pica_internal.h"

#include <string.h>

/* memcmp() != 0 for blocks of whole, aligned words, inline: a draw compares about 15 blocks of 3 to 6
 * words, where calling memcmp costs more than the compare */
typedef u32 __attribute__((may_alias)) word_any;
static inline __attribute__((always_inline)) bool words_differ(const void *a, const void *b, size_t bytes)
{
    const word_any *x = (const word_any *)a, *y = (const word_any *)b;
    u32 d = 0;
    for (size_t i = 0; i < bytes / 4; i++)
        d |= x[i] ^ y[i];
    return d != 0;
}

/* Shadow of the register state this layer owns. A setter only emits commands when the
 * value differs from what the GPU already has; pica_state_reset() invalidates everything. */
static struct {
    PicaTarget target; /* by value: callers rebuild targets in place and reuse their memory */
    bool target_valid;
    bool drawn; /* draws issued since the last framebuffer flush */

    u32 viewport[5];
    u16 vp_x, vp_y, vp_w, vp_h;
    u32 scissor[3];
    bool viewport_valid, scissor_valid;

    shaderProgram_s *program;

    u32 attr_format[2];
    u64 attr_perm;
    const PicaAttrib *last_attribs;
    int attr_count;
    u16 stride;
    u32 vbo_offset;
    bool layout_dirty, buffer_dirty;
    bool buffers_set; /* buffers 1-11 written (zero) since the reset: only buffer 0 changes */

    u32 tev[6][5];
    bool tev_valid[6];
    bool tev_default[6];
    u32 tev_buffer[2];
    bool tev_buffer_valid;

    u32 tex[3][5];
    u32 tex_type[3];
    u32 tex_units; /* enabled-unit bits */
    bool tex_valid[3];

    u32 access[4]; /* framebuffer color read/write, depth read/write (0x112-0x115) */
    u32 depth_color, depth_scale, depth_offset;
    float depth_scale_f, depth_offset_f;
    bool depth_map_valid;
    u32 stencil_test, stencil_op; /* 0: off (reset value) */
    u32 cull, alpha_test, blend_func, blend_color;
    bool effect_valid;

    /* projective draws (pica_projective): requested for the next draw; what the shader's bool
     * uniform and texture unit 0's mode are set to */
    bool proj_req, proj_bool, proj_tex;

    /* VSH texcoord affine transform (pica_tc_xform) */
    bool tcx_req, tcx_bool, tc_u_valid;
    float tc0_u[4], tc1_u[4];

    /* VSH viewport remap (pica_vp_remap) */
    bool vpr_req, vpr_bool, vpmap_valid;
    float vpmap_u[4];

    /* VSH viewport turn (pica_vp_turn) */
    bool vpt_req, vpt_bool;

    /* VSH viewport snap + depth remap (pica_vp_snap) */
    bool vps_req, vps_bool, vps_u_valid;
    float vpscale_u[4], vpoff_u[4];

    /* VSH stereoscopic shear (pica_stereo) */
    bool stereo_req, stereo_bool, stereo_u_valid;
    float stereo_u[4];

    /* Hardware fog (pica_fog) */
    u32 fog_mode;
    u32 fog_color;
    bool fog_color_valid, fog_lut_valid;
    float fog_mul, fog_off;
} S;

int pica_proj_bool_bit = -1; /* the vertex shader's "proj" bool uniform (pica_projective) */
int pica_tcx_bool_bit = -1;  /* the vertex shader's "tc_xform" bool uniform */
int pica_tc0_reg = -1, pica_tc1_reg = -1; /* float4 uniform registers c0..c95 */
int pica_vpr_bool_bit = -1, pica_vpmap_reg = -1; /* "vp_remap" bool + "u_vpmap" float4 */
int pica_vpt_bool_bit = -1; /* "vp_turn" bool */
int pica_vps_bool_bit = -1, pica_vpscale_reg = -1, pica_vpoff_reg = -1; /* "vp_snap" + uniforms */
int pica_stereo_bool_bit = -1, pica_stereo_reg = -1; /* "stereo_on" + "u_stereo" */

/* ---- reset / framebuffer ------------------------------------------------------------------ */

static void emit_tex_config(bool clear_cache)
{
    /* Bit 12 must stay set (as citro3d does); bit 13 makes unit 2 read texcoord1 (the vertex
     * shader outputs no texcoord2); bit 16 clears the texture cache. */
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0xB, S.tex_units | BIT(12) | BIT(13));
    if (clear_cache)
        GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, BIT(16));
}

void pica_state_reset(void)
{
    memset(&S, 0, sizeof(S));

    /* Fixed baseline that the rest of the layer assumes. */
    GPUCMD_AddWrite(GPUREG_LIGHTING_ENABLE0, 0);
    GPUCMD_AddWrite(GPUREG_LIGHTING_ENABLE1, 1);
    GPUCMD_AddWrite(GPUREG_STENCIL_TEST, 0);
    GPUCMD_AddWrite(GPUREG_STENCIL_OP, 0);
    GPUCMD_AddWrite(GPUREG_LOGIC_OP, GPU_LOGICOP_COPY);
    GPUCMD_AddMaskedWrite(GPUREG_COLOR_OPERATION, 7, 0xE40100); /* GL fragment mode + blending */
    GPUCMD_AddMaskedWrite(GPUREG_EARLYDEPTH_TEST1, 1, 0);
    GPUCMD_AddWrite(GPUREG_EARLYDEPTH_TEST2, 0);
    GPUCMD_AddWrite(GPUREG_TEXUNIT0_SHADOW, 1);
    emit_tex_config(true);

    PicaTev tev;
    pica_tev_default(&tev);
    for (int i = 0; i < 6; i++)
        pica_tev(i, &tev);
    pica_tev_buffer(0, 0, 0xFFFFFFFF);

    pica_depth_map(-1.0f, 0.0f);
    pica_depth_test(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    pica_cull(GPU_CULL_NONE);
    pica_alpha_test(false, GPU_ALWAYS, 0);
    pica_blend_off();
    pica_blend_color(0);
    pica_scissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    S.effect_valid = true; /* every effect register now holds its shadowed value */
}

bool pica_early_clear;
void pica_state_flush_framebuffer(void)
{
    if (!S.drawn)
        return;
    GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_FLUSH, 1);
    GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_INVALIDATE, 1);
    if (pica_early_clear) /* early depth is never used; the clear takes ~4 us of GPU time */
        GPUCMD_AddWrite(GPUREG_EARLYDEPTH_CLEAR, 1);
    S.drawn = false;
}

void pica_bind_target(const PicaTarget *t)
{
    PICA_CHECK(!t->color || !t->width || !t->height || t->width > 1024 || t->height > 1024 || (t->width & 7) || (t->height & 7),
               "target %p %ux%u", t->color, t->width, t->height);
    static const u8 color_size_code[] = {2, 1, 0, 0, 0}; /* RGBA8, RGB8, 5551, 565, RGBA4 */
    u32 p[4];

    if (S.target_valid && !words_differ(t, &S.target, sizeof(*t)))
        return;
    pica_state_flush_framebuffer();
    S.target = *t;
    S.target_valid = true;

    GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_INVALIDATE, 1);
    p[0] = t->depth ? osConvertVirtToPhys(t->depth) >> 3 : 0;
    p[1] = osConvertVirtToPhys(t->color) >> 3;
    p[2] = 0x01000000 | (((u32)(t->height - 1) & 0xFFF) << 12) | (t->width & 0xFFF);
    GPUCMD_AddIncrementalWrites(GPUREG_DEPTHBUFFER_LOC, p, 3);
    GPUCMD_AddWrite(GPUREG_RENDERBUF_DIM, p[2]);
    GPUCMD_AddWrite(GPUREG_DEPTHBUFFER_FORMAT, t->depth_fmt);
    GPUCMD_AddWrite(GPUREG_COLORBUFFER_FORMAT, color_size_code[t->color_fmt] | ((u32)t->color_fmt << 16));
    GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_BLOCK32, 0);

    u32 depth_mask = !t->depth ? 0 : t->depth_fmt == GPU_RB_DEPTH24_STENCIL8 ? 0x3 : 0x2;
    p[0] = p[1] = 0xF;          /* color read / write */
    p[2] = p[3] = depth_mask;   /* depth read / write */
    GPUCMD_AddIncrementalWrites(GPUREG_COLORBUFFER_READ, p, 4);
    memcpy(S.access, p, sizeof(S.access));
}

/* Framebuffer access (0x112-0x115) for the following draws; bench.c only. Switching the color
 * read off is 22% cheaper per fragment on hardware (bench gpu_draw_flat_vram_noread), but the GPU
 * then writes whole 8x8 tiles: pixels a draw does not cover in a tile it touches become garbage
 * (hardware self-test 2026-11-16: 286 color and 947 depth words wrong in a 64x64 scene). So
 * games keep everything on. A change flushes the framebuffer cache first. */
void pica_fb_access(const u32 a[4])
{
    if (!words_differ(a, S.access, sizeof(S.access)))
        return;
    if (S.drawn) { /* tiles cached under the old access mode go out first */
        GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_FLUSH, 1);
        GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_INVALIDATE, 1);
        S.drawn = false;
    }
    memcpy(S.access, a, sizeof(S.access));
    GPUCMD_AddIncrementalWrites(GPUREG_COLORBUFFER_READ, (u32 *)a, 4);
}

void pica_viewport(u16 x, u16 y, u16 w, u16 h)
{
    PICA_CHECK(!w || !h || w > 2048 || h > 2048 || x > 1024 || y > 1024, "viewport %u,%u %ux%u", x, y, w, h);
    if (S.viewport_valid && x == S.vp_x && y == S.vp_y && w == S.vp_w && h == S.vp_h)
        return;
    S.vp_x = x; S.vp_y = y; S.vp_w = w; S.vp_h = h;
    u32 v[5];
    v[0] = f32tof24(w / 2.0f);
    v[1] = f32tof31(2.0f / w) << 1;
    v[2] = f32tof24(h / 2.0f);
    v[3] = f32tof31(2.0f / h) << 1;
    v[4] = ((u32)y << 16) | x;
    if (S.viewport_valid && !words_differ(v, S.viewport, sizeof(v)))
        return;
    memcpy(S.viewport, v, sizeof(v));
    S.viewport_valid = true;
    GPUCMD_AddIncrementalWrites(GPUREG_VIEWPORT_WIDTH, v, 4);
    GPUCMD_AddWrite(GPUREG_VIEWPORT_XY, v[4]);
}

void pica_scissor(GPU_SCISSORMODE mode, u16 left, u16 top, u16 right, u16 bottom)
{
    PICA_CHECK(mode != GPU_SCISSOR_DISABLE && (right <= left || bottom <= top || right > 1024 || bottom > 1024),
               "scissor mode %d %u,%u-%u,%u", (int)mode, left, top, right, bottom);
    u32 s[3] = {mode, 0, 0};
    if (mode != GPU_SCISSOR_DISABLE) {
        s[1] = ((u32)top << 16) | left;
        s[2] = ((u32)(bottom - 1) << 16) | (u16)(right - 1);
    }
    if (S.scissor_valid && !words_differ(s, S.scissor, sizeof(s)))
        return;
    memcpy(S.scissor, s, sizeof(s));
    S.scissor_valid = true;
    GPUCMD_AddIncrementalWrites(GPUREG_SCISSORTEST_MODE, s, 3);
}

/* ---- shaders / uniforms --------------------------------------------------------------------- */

static void upload_shader_constants(const shaderInstance_s *si)
{
    /* shaderProgramConfigure uploads code and output maps but not the .constf/.consti/.constb
     * values baked into the DVLE; those are sent here. */
    for (int i = 0; i < si->numFloat24Uniforms; i++)
        GPUCMD_AddIncrementalWrites(GPUREG_VSH_FLOATUNIFORM_CONFIG, (u32 *)&si->float24Uniforms[i], 4);
    for (int i = 0; i < 4; i++)
        if (si->intUniformMask & BIT(i))
            GPUCMD_AddWrite(GPUREG_VSH_INTUNIFORM_I0 + i, si->intUniforms[i]);
    GPUCMD_AddWrite(GPUREG_VSH_BOOLUNIFORM, 0x7FFF0000 | (si->boolUniforms & si->boolUniformMask));
}

void pica_bind_program(shaderProgram_s *prog)
{
    if (prog == S.program)
        return;
    if (!prog->vertexShader) {
        printf("\x1b[24;0Hbind_program %p: no vertex shader (lr %p)\n", (void *)prog, __builtin_return_address(0));
        return;
    }
    S.program = prog;
    shaderProgramConfigure(prog, true, true);
    upload_shader_constants(prog->vertexShader);
    S.proj_bool = false; /* the program's own bool uniforms (proj/tc_xform/vp_remap/vp_turn off) were written */
    S.tcx_bool = false;
    S.tc_u_valid = false;
    S.vpr_bool = false;
    S.vpmap_valid = false;
    S.vpt_bool = false;
    S.vps_bool = false;
    S.vps_u_valid = false;
    S.stereo_bool = false;
    S.stereo_u_valid = false;
    S.layout_dirty = true; /* input configuration must follow the program */
}

void pica_forget_program(const shaderProgram_s *prog)
{
    if (S.program == prog)
        S.program = NULL;
}

void pica_uniform4fv(int reg, const float *xyzw, int count)
{
    u32 words[16 * 4];

    while (count > 0) {
        int n = count > 16 ? 16 : count;
        for (int i = 0; i < n; i++) {
            /* The data FIFO takes components in reverse order: w, z, y, x. */
            for (int c = 0; c < 4; c++)
                memcpy(&words[i * 4 + c], &xyzw[i * 4 + (3 - c)], 4);
        }
        GPUCMD_AddWrite(GPUREG_VSH_FLOATUNIFORM_CONFIG, 0x80000000u | (u32)reg); /* float32 mode */
        GPUCMD_AddWrites(GPUREG_VSH_FLOATUNIFORM_DATA, words, n * 4);
        reg += n;
        xyzw += n * 4;
        count -= n;
    }
}

void pica_uniform_matrix(int reg, const float rows[4][4])
{
    pica_uniform4fv(reg, &rows[0][0], 4);
}

/* ---- vertex input ----------------------------------------------------------------------------- */

void pica_vertex_layout(const PicaAttrib *attribs, int count, u16 stride)
{
    if (!S.layout_dirty && attribs == S.last_attribs && count == S.attr_count && stride == S.stride)
        return;
    u32 fmt[2] = {0, 0xFFFu << 16};
    u64 perm = 0;

    for (int i = 0; i < count; i++) {
        if (i < 8)
            fmt[0] |= GPU_ATTRIBFMT(i, attribs[i].count, attribs[i].format);
        else
            fmt[1] |= GPU_ATTRIBFMT(i - 8, attribs[i].count, attribs[i].format);
        fmt[1] = (fmt[1] & ~(0xF0000000u | BIT(i + 16))) | ((u32)i << 28);
        perm |= (u64)i << (i * 4);
    }
    if (!S.layout_dirty && count == S.attr_count && stride == S.stride &&
        !words_differ(fmt, S.attr_format, sizeof(fmt))) {
        S.last_attribs = attribs;
        return;
    }
    memcpy(S.attr_format, fmt, sizeof(fmt));
    S.attr_perm = perm;
    S.last_attribs = attribs;
    S.attr_count = count;
    S.stride = stride;
    S.layout_dirty = true;
    S.buffer_dirty = true;
}

void pica_vertex_buffer(const void *data)
{
    u32 off = osConvertVirtToPhys(data) - PICA_BUFFER_BASE_PADDR;
    if (off != S.vbo_offset)
        S.buffer_dirty = true;
    S.vbo_offset = off;
}

void pica_projective(bool on)
{
    S.proj_req = on && pica_proj_bool_bit >= 0;
}

void pica_tc_xform(bool on, const float tc0[4], const float tc1[4])
{
    if (!on || pica_tcx_bool_bit < 0 || pica_tc0_reg < 0 || pica_tc1_reg < 0) {
        S.tcx_req = false;
        return;
    }
    S.tcx_req = true;
    if (!S.tc_u_valid || words_differ(S.tc0_u, tc0, 16) != 0) {
        memcpy(S.tc0_u, tc0, 16);
        pica_uniform4fv(pica_tc0_reg, S.tc0_u, 1);
    }
    if (!S.tc_u_valid || words_differ(S.tc1_u, tc1, 16) != 0) {
        memcpy(S.tc1_u, tc1, 16);
        pica_uniform4fv(pica_tc1_reg, S.tc1_u, 1);
    }
    S.tc_u_valid = true;
}

void pica_vp_remap(bool on, const float vpmap[4])
{
    if (!on || pica_vpr_bool_bit < 0 || pica_vpmap_reg < 0) {
        S.vpr_req = false;
        return;
    }
    S.vpr_req = true;
    if (!S.vpmap_valid || words_differ(S.vpmap_u, vpmap, 16) != 0) {
        memcpy(S.vpmap_u, vpmap, 16);
        pica_uniform4fv(pica_vpmap_reg, S.vpmap_u, 1);
        S.vpmap_valid = true;
    }
}

void pica_vp_turn(bool on)
{
    S.vpt_req = on && pica_vpt_bool_bit >= 0;
}

void pica_vp_snap(bool on, const float vpscale[4], const float vpoff[4])
{
    if (!on || pica_vps_bool_bit < 0 || pica_vpscale_reg < 0 || pica_vpoff_reg < 0) {
        S.vps_req = false;
        return;
    }
    S.vps_req = true;
    if (!S.vps_u_valid || words_differ(S.vpscale_u, vpscale, 16) != 0) {
        memcpy(S.vpscale_u, vpscale, 16);
        pica_uniform4fv(pica_vpscale_reg, S.vpscale_u, 1);
    }
    if (!S.vps_u_valid || words_differ(S.vpoff_u, vpoff, 16) != 0) {
        memcpy(S.vpoff_u, vpoff, 16);
        pica_uniform4fv(pica_vpoff_reg, S.vpoff_u, 1);
    }
    S.vps_u_valid = true;
}

void pica_stereo(bool on, const float stereo[4])
{
    if (!on || !stereo || pica_stereo_bool_bit < 0 || pica_stereo_reg < 0) {
        S.stereo_req = false;
        return;
    }
    S.stereo_req = true;
    if (!S.stereo_u_valid || words_differ(S.stereo_u, stereo, 16) != 0) {
        memcpy(S.stereo_u, stereo, 16);
        pica_uniform4fv(pica_stereo_reg, S.stereo_u, 1);
        S.stereo_u_valid = true;
    }
}

void pica_fog(bool on, u32 rgba, float mul, float off)
{
    const u32 mode = on ? (u32)GPU_FOG : 0u;
    if (pica_nocache || mode != S.fog_mode) {
        S.fog_mode = mode;
        if (S.tev_buffer_valid) {
            S.tev_buffer[0] = (S.tev_buffer[0] & ~0x7u) | mode;
            GPUCMD_AddMaskedWrite(GPUREG_TEXENV_UPDATE_BUFFER, 0x7, S.tev_buffer[0]);
        }
    }
    if (!on)
        return;
    if (pica_nocache || !S.fog_color_valid || rgba != S.fog_color) {
        S.fog_color = rgba;
        S.fog_color_valid = true;
        GPUCMD_AddWrite(GPUREG_FOG_COLOR, rgba);
    }
    if (!S.fog_lut_valid || mul != S.fog_mul || off != S.fog_off) {
        S.fog_mul = mul;
        S.fog_off = off;
        S.fog_lut_valid = true;
        u32 lut[128];
        float vals[129];
        for (int i = 0; i <= 128; i++) {
            const float d = (float)i / 128.0f;
            float f = (2.0f * d - 1.0f) * mul + off;
            if (f < 0.0f) f = 0.0f;
            if (f > 1.0f) f = 1.0f;
            vals[i] = 1.0f - f;
        }
        for (int i = 0; i < 128; i++) {
            float v = vals[i] * 2048.0f;
            u32 vu = v <= 0.0f ? 0u : v >= 2048.0f ? 0x7FFu : (u32)v;
            float df = (vals[i + 1] - vals[i]) * 2048.0f;
            int di = df < -4096.0f ? -4096 : df > 4095.0f ? 4095 : (int)df;
            lut[i] = (vu << 13) | ((u32)di & 0x1FFFu);
        }
        GPUCMD_AddWrite(GPUREG_FOG_LUT_INDEX, 0);
        GPUCMD_AddWrites(GPUREG_FOG_LUT_DATA0, lut, 128);
    }
}

void pica_state_prepare_draw(void)
{
    if (pica_gpucheck && S.target_valid)
        for (int u = 0; u < 3; u++) {
            const u32 addr = S.tex[u][4] << 3;
            PICA_CHECK((S.tex_units & BIT(u)) && S.tex_valid[u] &&
                           (addr == osConvertVirtToPhys(S.target.color) ||
                            (S.target.depth && addr == osConvertVirtToPhys(S.target.depth))),
                       "render feedback unit %d texture %08lx", u, (unsigned long)addr);
        }
    /* projective draw + VSH texcoord xform + VSH viewport remap/turn/snap + stereo: bool uniforms updated together */
    if (S.proj_req != S.proj_bool || S.tcx_req != S.tcx_bool ||
        S.vpr_req != S.vpr_bool || S.vpt_req != S.vpt_bool || S.vps_req != S.vps_bool ||
        S.stereo_req != S.stereo_bool) {
        const shaderInstance_s *si = S.program ? S.program->vertexShader : NULL;
        u32 b = si ? (si->boolUniforms & si->boolUniformMask) : 0;
        if (S.proj_req && pica_proj_bool_bit >= 0)
            b |= BIT(pica_proj_bool_bit);
        if (S.tcx_req && pica_tcx_bool_bit >= 0)
            b |= BIT(pica_tcx_bool_bit);
        if (S.vpr_req && pica_vpr_bool_bit >= 0)
            b |= BIT(pica_vpr_bool_bit);
        if (S.vpt_req && pica_vpt_bool_bit >= 0)
            b |= BIT(pica_vpt_bool_bit);
        if (S.vps_req && pica_vps_bool_bit >= 0)
            b |= BIT(pica_vps_bool_bit);
        if (S.stereo_req && pica_stereo_bool_bit >= 0)
            b |= BIT(pica_stereo_bool_bit);
        GPUCMD_AddWrite(GPUREG_VSH_BOOLUNIFORM, 0x7FFF0000 | b);
        S.proj_bool = S.proj_req;
        S.tcx_bool = S.tcx_req;
        S.vpr_bool = S.vpr_req;
        S.vpt_bool = S.vpt_req;
        S.vps_bool = S.vps_req;
        S.stereo_bool = S.stereo_req;
    }
    if (S.tex_valid[0] && S.proj_req != S.proj_tex) {
        const u32 p0 = (S.tex[0][2] & ~GPU_TEXTURE_MODE(7)) | (S.proj_req ? GPU_TEXTURE_MODE(GPU_TEX_PROJECTION) : 0);
        GPUCMD_AddWrite(GPUREG_TEXUNIT0_PARAM, p0);
        S.proj_tex = S.proj_req;
    }
    S.proj_req = false;
    S.tcx_req = false;
    S.vpr_req = false;
    S.vpt_req = false;
    S.vps_req = false;
    S.stereo_req = false;
    if (S.layout_dirty) {
        GPUCMD_AddIncrementalWrites(GPUREG_ATTRIBBUFFERS_FORMAT_LOW, S.attr_format, 2);
        GPUCMD_AddMaskedWrite(GPUREG_VSH_INPUTBUFFER_CONFIG, 0xB, 0xA0000000u | (S.attr_count - 1));
        GPUCMD_AddWrite(GPUREG_VSH_NUM_ATTR, S.attr_count - 1);
        const u32 perm[2] = {(u32)S.attr_perm, (u32)(S.attr_perm >> 32)};
        GPUCMD_AddIncrementalWrites(GPUREG_VSH_ATTRIBUTES_PERMUTATION_LOW, perm, 2);
        S.layout_dirty = false;
    }
    if (S.buffer_dirty) {
        /* Buffer 0 holds all attributes interleaved; buffers 1-11 are unused. Each draw has its
         * own vertex memory, so buffer 0 changes per draw: the rest is written once per reset. */
        if (S.buffers_set) {
            u32 cfg[3] = {
                S.vbo_offset,
                (u32)S.attr_perm,
                (u32)(S.attr_perm >> 32) | ((u32)S.stride << 16) | ((u32)S.attr_count << 28),
            };
            GPUCMD_AddIncrementalWrites(GPUREG_ATTRIBBUFFER0_OFFSET, cfg, 3);
        } else {
            u32 cfg[12 * 3];
            memset(cfg, 0, sizeof(cfg));
            cfg[0] = S.vbo_offset;
            cfg[1] = (u32)S.attr_perm;
            cfg[2] = (u32)(S.attr_perm >> 32) | ((u32)S.stride << 16) | ((u32)S.attr_count << 28);
            GPUCMD_AddWrite(GPUREG_ATTRIBBUFFERS_LOC, PICA_BUFFER_BASE_PADDR >> 3);
            GPUCMD_AddIncrementalWrites(GPUREG_ATTRIBBUFFER0_OFFSET, cfg, 12 * 3);
            S.buffers_set = true;
        }
        S.buffer_dirty = false;
    }
    S.drawn = true;
}

/* ---- texture combiners ------------------------------------------------------------------------ */

void pica_tev_default(PicaTev *t)
{
    memset(t, 0, sizeof(*t));
    t->src_rgb = t->src_alpha = GPU_TEVSOURCES(GPU_PREVIOUS, 0, 0);
    t->func_rgb = t->func_alpha = GPU_REPLACE;
    t->color = 0xFFFFFFFF;
}

void pica_tev(int stage, const PicaTev *t)
{
    u32 r[5];
    r[0] = t->src_rgb | ((u32)t->src_alpha << 16);
    r[1] = t->op_rgb | ((u32)t->op_alpha << 12);
    r[2] = t->func_rgb | ((u32)t->func_alpha << 16);
    r[3] = t->color;
    r[4] = t->scale_rgb | ((u32)t->scale_alpha << 16);
    if (!pica_nocache && S.tev_valid[stage] && !words_differ(r, S.tev[stage], sizeof(r)))
        return;
    memcpy(S.tev[stage], r, sizeof(r));
    S.tev_valid[stage] = true;
    S.tev_default[stage] = false;
    /* Stages 4 and 5 live after the fog registers. */
    int slot = stage < 4 ? stage : stage + 2;
    GPUCMD_AddIncrementalWrites(GPUREG_TEXENV0_SOURCE + slot * 8, r, 5);
}

void pica_tev_default_tail(int from_stage)
{
    static const u32 def_r[5] = {
        GPU_TEVSOURCES(GPU_PREVIOUS, 0, 0) | ((u32)GPU_TEVSOURCES(GPU_PREVIOUS, 0, 0) << 16),
        0,
        GPU_REPLACE | ((u32)GPU_REPLACE << 16),
        0xFFFFFFFFu,
        0
    };
    for (int stage = from_stage; stage < 6; stage++) {
        if (!pica_nocache && S.tev_default[stage])
            continue;
        if (!pica_nocache && S.tev_valid[stage] && !words_differ(def_r, S.tev[stage], sizeof(def_r))) {
            S.tev_default[stage] = true;
            continue;
        }
        memcpy(S.tev[stage], def_r, sizeof(def_r));
        S.tev_valid[stage] = true;
        S.tev_default[stage] = true;
        int slot = stage < 4 ? stage : stage + 2;
        GPUCMD_AddIncrementalWrites(GPUREG_TEXENV0_SOURCE + slot * 8, def_r, 5);
    }
}

void pica_tev_buffer(u8 rgb_mask, u8 alpha_mask, u32 buffer_color)
{
    u32 b[2];
    b[0] = ((u32)(rgb_mask & 0xF) << 8) | ((u32)(alpha_mask & 0xF) << 12) | (S.fog_mode & 0x7u);
    b[1] = buffer_color;
    if (!pica_nocache && S.tev_buffer_valid && !words_differ(b, S.tev_buffer, sizeof(b)))
        return;
    memcpy(S.tev_buffer, b, sizeof(b));
    S.tev_buffer_valid = true;
    GPUCMD_AddMaskedWrite(GPUREG_TEXENV_UPDATE_BUFFER, 0x7, b[0]);
    GPUCMD_AddWrite(GPUREG_TEXENV_BUFFER_COLOR, b[1]);
}

/* ---- textures ----------------------------------------------------------------------------------- */

void pica_texture(int unit, const void *data, u16 width, u16 height, GPU_TEXCOLOR fmt, u32 param)
{
    static const u16 base_reg[3] = {GPUREG_TEXUNIT0_BORDER_COLOR, GPUREG_TEXUNIT1_BORDER_COLOR,
                                    GPUREG_TEXUNIT2_BORDER_COLOR};
    static const u16 type_reg[3] = {GPUREG_TEXUNIT0_TYPE, GPUREG_TEXUNIT1_TYPE, GPUREG_TEXUNIT2_TYPE};
    u32 units = S.tex_units;

    if (!data) {
        units &= ~BIT(unit);
        if (units != S.tex_units) {
            S.tex_units = units;
            emit_tex_config(false);
        }
        S.tex_valid[unit] = false;
        return;
    }

    /* sizes that are not powers of two but multiples of 8 are fine (video.c self-test) */
    PICA_CHECK(width < 8 || height < 8 || width > 1024 || height > 1024 || (width & 7) || (height & 7) || ((u32)data & 7),
               "texture unit %d %p %ux%u fmt %d", unit, data, width, height, (int)fmt);
    u32 r[5];
    r[0] = 0;                                   /* border color */
    r[1] = height | ((u32)width << 16);         /* dimensions */
    r[2] = param;                               /* filters, wrap, mode */
    r[3] = 0;                                   /* LOD */
    r[4] = osConvertVirtToPhys(data) >> 3;      /* address */

    bool changed = pica_nocache || !S.tex_valid[unit] || words_differ(r, S.tex[unit], sizeof(r)) || S.tex_type[unit] != (u32)fmt;
    if (changed) {
        memcpy(S.tex[unit], r, sizeof(r));
        S.tex_type[unit] = fmt;
        S.tex_valid[unit] = true;
        GPUCMD_AddIncrementalWrites(base_reg[unit], r, 5);
        GPUCMD_AddWrite(type_reg[unit], fmt);
        if (unit == 0)
            S.proj_tex = false; /* written with the caller's (2D) mode */
    }
    units |= BIT(unit);
    if (changed || units != S.tex_units) {
        S.tex_units = units;
        emit_tex_config(changed);
    }
}

void pica_texture_flush_cache(void)
{
    emit_tex_config(true);
}

/* ---- fragment operations ------------------------------------------------------------------------ */

void pica_depth_test(bool enable, GPU_TESTFUNC func, u32 writemask)
{
    u32 v = (enable ? 1u : 0u) | ((u32)(func & 7) << 4) | (writemask << 8);
    if (!pica_nocache && S.effect_valid && v == S.depth_color)
        return;
    S.depth_color = v;
    GPUCMD_AddWrite(GPUREG_DEPTH_COLOR_MASK, v);
    GPUCMD_AddMaskedWrite(GPUREG_GAS_DELTAZ_DEPTH, 0x8, (u32)GPU_MAKEGASDEPTHFUNC(func) << 24);
}

void pica_stencil(bool enable, GPU_TESTFUNC func, u8 ref)
{
    const u32 t = enable ? 1u | ((u32)(func & 7) << 4) | (0xFFu << 8) | ((u32)ref << 16) | (0xFFu << 24) : 0;
    const u32 op = enable ? (u32)GPU_STENCIL_KEEP | ((u32)GPU_STENCIL_KEEP << 4) | ((u32)GPU_STENCIL_REPLACE << 8) : 0;
    if (pica_nocache || t != S.stencil_test) {
        S.stencil_test = t;
        GPUCMD_AddWrite(GPUREG_STENCIL_TEST, t);
    }
    if (pica_nocache || op != S.stencil_op) {
        S.stencil_op = op;
        GPUCMD_AddWrite(GPUREG_STENCIL_OP, op);
    }
}

void pica_depth_map(float scale, float offset)
{
    if (!pica_nocache && S.depth_map_valid && scale == S.depth_scale_f && offset == S.depth_offset_f)
        return;
    u32 s = f32tof24(scale), o = f32tof24(offset);
    S.depth_scale_f = scale;
    S.depth_offset_f = offset;
    S.depth_map_valid = true;
    if (!pica_nocache && S.effect_valid && s == S.depth_scale && o == S.depth_offset)
        return;
    S.depth_scale = s;
    S.depth_offset = o;
    u32 v[2] = {s, o};
    GPUCMD_AddWrite(GPUREG_DEPTHMAP_ENABLE, 1);
    GPUCMD_AddIncrementalWrites(GPUREG_DEPTHMAP_SCALE, v, 2);
}

void pica_cull(GPU_CULLMODE mode)
{
    if (!pica_nocache && S.effect_valid && S.cull == (u32)mode)
        return;
    S.cull = mode;
    GPUCMD_AddWrite(GPUREG_FACECULLING_CONFIG, mode & 3);
}

void pica_alpha_test(bool enable, GPU_TESTFUNC func, u8 ref)
{
    u32 v = (enable ? 1u : 0u) | ((u32)(func & 7) << 4) | ((u32)ref << 8);
    if (!pica_nocache && S.effect_valid && v == S.alpha_test)
        return;
    S.alpha_test = v;
    GPUCMD_AddWrite(GPUREG_FRAGOP_ALPHA_TEST, v);
}

void pica_blend(GPU_BLENDEQUATION eq_rgb, GPU_BLENDEQUATION eq_a, GPU_BLENDFACTOR src_rgb,
                GPU_BLENDFACTOR dst_rgb, GPU_BLENDFACTOR src_a, GPU_BLENDFACTOR dst_a)
{
    u32 v = eq_rgb | ((u32)eq_a << 8) | ((u32)src_rgb << 16) | ((u32)dst_rgb << 20) |
            ((u32)src_a << 24) | ((u32)dst_a << 28);
    if (!pica_nocache && S.effect_valid && v == S.blend_func)
        return;
    S.blend_func = v;
    GPUCMD_AddWrite(GPUREG_BLEND_FUNC, v);
}

void pica_blend_off(void)
{
    pica_blend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
}

void pica_blend_color(u32 rgba)
{
    if (!pica_nocache && S.effect_valid && rgba == S.blend_color)
        return;
    S.blend_color = rgba;
    GPUCMD_AddWrite(GPUREG_BLEND_COLOR, rgba);
}

/* ---- draws -------------------------------------------------------------------------------------- */

/* DEV hang diagnosis: the last draws, dumped by pica_debug_dump when the GPU stops */
typedef struct {
    u32 seq, vi, prim, n, vbo, ibo, maxi, cmdw, proj, tex0;
} DrawRec;
static DrawRec g_dr[32];
static u32 g_dr_seq;
unsigned pica_bad_offsets; /* buffer offsets the GPU's 28-bit fields cannot hold */
static void note_draw(u32 prim, u32 n, u32 ibo, u32 maxi)
{
    extern unsigned ctr64_vi_count;
    DrawRec *r = &g_dr[g_dr_seq & 31];
    r->seq = g_dr_seq++;
    r->vi = ctr64_vi_count;
    r->prim = prim;
    r->n = n;
    r->vbo = S.vbo_offset;
    r->ibo = ibo;
    r->maxi = maxi;
    r->cmdw = gpuCmdBufOffset;
    r->proj = S.proj_bool;
    r->tex0 = S.tex[0][2];
    if (S.vbo_offset >= 0x10000000u || ibo >= 0x10000000u)
        pica_bad_offsets++;
}

void pica_state_debug(FILE *f)
{
    fprintf(f, "draws %lu bad offsets %u; last (seq vi prim n vbo ibo maxi cmdw proj tex0):\n",
            (unsigned long)g_dr_seq, pica_bad_offsets);
    for (u32 i = 0; i < 32; i++) {
        const DrawRec *r = &g_dr[(g_dr_seq + i) & 31];
        if (r->seq || r->n)
            fprintf(f, "  %lu %lu %lu %lu %08lx %08lx %lu %lu %lu %08lx\n", (unsigned long)r->seq,
                    (unsigned long)r->vi, (unsigned long)r->prim, (unsigned long)r->n, (unsigned long)r->vbo,
                    (unsigned long)r->ibo, (unsigned long)r->maxi, (unsigned long)r->cmdw,
                    (unsigned long)r->proj, (unsigned long)r->tex0);
    }
}

/* Plain vertex lists are drawn as indexed draws through a fixed 0, 1, 2... index buffer, so the
 * GPU never switches between array and indexed mode. Mixing both (indexed triangle lists with
 * plain clipped lists / rectangles) hung the hardware GPU now and then (Mario Kart 64 at its
 * first frames, 2026-11-18; never in Azahar). Dev switch directarrays.txt: real array draws. */
bool pica_direct_arrays;
static u16 *g_seq_idx;

void pica_draw_arrays(GPU_Primitive_t prim, u32 first, u32 count)
{
    if (!count)
        return; /* the hardware GPU hangs on a draw of 0 vertices (Azahar does not) */
    if (!pica_direct_arrays && first + count <= 0x10000) {
        if (!g_seq_idx) {
            g_seq_idx = linearMemAlign(0x10000 * 2, 16);
            if (g_seq_idx) {
                for (u32 i = 0; i < 0x10000; i++)
                    g_seq_idx[i] = (u16)i;
                GSPGPU_FlushDataCache(g_seq_idx, 0x10000 * 2);
            }
        }
        if (g_seq_idx) {
            pica_draw_elements(prim, g_seq_idx + first, count);
            return;
        }
    }
    pica_state_prepare_draw();
    GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 2, prim);
    GPUCMD_AddWrite(GPUREG_RESTART_PRIMITIVE, 1);
    GPUCMD_AddWrite(GPUREG_INDEXBUFFER_CONFIG, 0x80000000); /* required even without indices */
    GPUCMD_AddWrite(GPUREG_NUMVERTICES, count);
    GPUCMD_AddWrite(GPUREG_VERTEX_OFFSET, first);
    GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 1, 1);
    GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 0);
    GPUCMD_AddWrite(GPUREG_DRAWARRAYS, 1);
    GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 1);
    GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 1, 0);
    GPUCMD_AddWrite(GPUREG_VTX_FUNC, 1); /* clear the post-vertex cache */
    note_draw(prim, count, 0xFFFFFFFFu, first + count - 1);
}

void pica_draw_elements(GPU_Primitive_t prim, const u16 *indices, u32 count)
{
    if (!count)
        return; /* as pica_draw_arrays */
    PICA_CHECK((prim == GPU_TRIANGLES && count % 3) || ((u32)indices & 1) || count > 0x10000, "draw_elements prim %d count %lu", (int)prim, (unsigned long)count);
    u32 off = osConvertVirtToPhys(indices) - PICA_BUFFER_BASE_PADDR;
    bool tris = prim == GPU_TRIANGLES;

    pica_state_prepare_draw();
    GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 2, tris ? GPU_GEOMETRY_PRIM : prim);
    GPUCMD_AddWrite(GPUREG_RESTART_PRIMITIVE, 1);
    GPUCMD_AddWrite(GPUREG_INDEXBUFFER_CONFIG, off | (1u << 31)); /* 16-bit indices */
    GPUCMD_AddWrite(GPUREG_NUMVERTICES, count);
    GPUCMD_AddWrite(GPUREG_VERTEX_OFFSET, 0);
    if (tris) {
        GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG, 2, 0x100);
        GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 2, 0x100);
    }
    GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 0);
    GPUCMD_AddWrite(GPUREG_DRAWELEMENTS, 1);
    GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 1);
    if (tris) {
        GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG, 2, 0);
        GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 2, 0);
    }
    GPUCMD_AddWrite(GPUREG_VTX_FUNC, 1);
    /* written twice, as citro3d does (C3D_DrawElements): a single write after an indexed draw
     * is suspected of leaving the GPU in indexed mode now and then, which hangs the next
     * non-indexed draw (hardware: hangs at the first frame after a state load, 2026-11-18) */
    GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 0x8, 0);
    GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 0x8, 0);
    u32 maxi = 0;
    if (pica_gpucheck) {
        for (u32 i = 0; i < count; i++)
            if (indices[i] > maxi)
                maxi = indices[i];
    }
    note_draw(prim, count, off, maxi);
}

/* ---- save / restore ---------------------------------------------------------------------------- */

/* A draw slipped in between a draw's state setup and the draw itself (the shadow copies of
 * ContextImplPica::shadowDraw): pica_state_save() before it, pica_state_restore() after it puts
 * back every register this layer shadows the way it was (the slipped-in draw goes out of the
 * framebuffer cache first). Vertex shader uniforms are not shadowed: the slipped-in draw must not
 * change them (same program, no uniform writes). */
static __typeof__(S) Ssave;

void pica_state_save(void)
{
    Ssave = S;
    S.proj_req = false;
    S.tcx_req = false;
    S.vpr_req = false;
    S.vpt_req = false;
    S.vps_req = false;
    S.stereo_req = false;
    pica_stencil(false, GPU_ALWAYS, 0); /* internal draws: no stencil (the next game draw sets it again) */
    pica_fog(false, 0, 0, 0);
}

void pica_state_restore(void)
{
    /* target first: switching flushes what was drawn into the other one */
    if (Ssave.target_valid) {
        pica_bind_target(&Ssave.target);
    } else {
        pica_state_flush_framebuffer();
        S.target_valid = false;
    }
    if (words_differ(S.access, Ssave.access, sizeof(S.access))) {
        pica_state_flush_framebuffer();
        memcpy(S.access, Ssave.access, sizeof(S.access));
        GPUCMD_AddIncrementalWrites(GPUREG_COLORBUFFER_READ, S.access, 4);
    }

    if (Ssave.viewport_valid && (!S.viewport_valid || words_differ(S.viewport, Ssave.viewport, sizeof(S.viewport)))) {
        GPUCMD_AddIncrementalWrites(GPUREG_VIEWPORT_WIDTH, Ssave.viewport, 4);
        GPUCMD_AddWrite(GPUREG_VIEWPORT_XY, Ssave.viewport[4]);
    }
    memcpy(S.viewport, Ssave.viewport, sizeof(S.viewport));
    /* the arguments too: pica_viewport compares those first, and left at the slipped-in draw's
     * they skipped the next shadow draw's viewport (it drew with the game's: shadow draw test
     * failed on hardware, 2026-11-27) */
    S.vp_x = Ssave.vp_x;
    S.vp_y = Ssave.vp_y;
    S.vp_w = Ssave.vp_w;
    S.vp_h = Ssave.vp_h;
    S.viewport_valid = Ssave.viewport_valid;
    if (Ssave.scissor_valid && (!S.scissor_valid || words_differ(S.scissor, Ssave.scissor, sizeof(S.scissor))))
        GPUCMD_AddIncrementalWrites(GPUREG_SCISSORTEST_MODE, Ssave.scissor, 3);
    memcpy(S.scissor, Ssave.scissor, sizeof(S.scissor));
    S.scissor_valid = Ssave.scissor_valid;

    if (Ssave.program && Ssave.program != S.program)
        pica_bind_program(Ssave.program);

    /* vertex input: written again at the next draw */
    memcpy(S.attr_format, Ssave.attr_format, sizeof(S.attr_format));
    S.attr_perm = Ssave.attr_perm;
    S.attr_count = Ssave.attr_count;
    S.last_attribs = Ssave.last_attribs;
    S.stride = Ssave.stride;
    S.vbo_offset = Ssave.vbo_offset;
    S.layout_dirty = S.buffer_dirty = true;

    for (int i = 0; i < 6; i++) {
        if (Ssave.tev_valid[i] && (!S.tev_valid[i] || words_differ(S.tev[i], Ssave.tev[i], sizeof(S.tev[i])))) {
            const int slot = i < 4 ? i : i + 2;
            GPUCMD_AddIncrementalWrites(GPUREG_TEXENV0_SOURCE + slot * 8, Ssave.tev[i], 5);
        }
        memcpy(S.tev[i], Ssave.tev[i], sizeof(S.tev[i]));
        S.tev_valid[i] = Ssave.tev_valid[i];
        S.tev_default[i] = Ssave.tev_default[i];
    }
    if (Ssave.tev_buffer_valid &&
        (!S.tev_buffer_valid || words_differ(S.tev_buffer, Ssave.tev_buffer, sizeof(S.tev_buffer)))) {
        GPUCMD_AddMaskedWrite(GPUREG_TEXENV_UPDATE_BUFFER, 0x7, Ssave.tev_buffer[0]);
        GPUCMD_AddWrite(GPUREG_TEXENV_BUFFER_COLOR, Ssave.tev_buffer[1]);
    }
    memcpy(S.tev_buffer, Ssave.tev_buffer, sizeof(S.tev_buffer));
    S.tev_buffer_valid = Ssave.tev_buffer_valid;

    static const u16 base_reg[3] = {GPUREG_TEXUNIT0_BORDER_COLOR, GPUREG_TEXUNIT1_BORDER_COLOR,
                                    GPUREG_TEXUNIT2_BORDER_COLOR};
    static const u16 type_reg[3] = {GPUREG_TEXUNIT0_TYPE, GPUREG_TEXUNIT1_TYPE, GPUREG_TEXUNIT2_TYPE};
    for (int u = 0; u < 3; u++) {
        if (Ssave.tex_valid[u] && (!S.tex_valid[u] || words_differ(S.tex[u], Ssave.tex[u], sizeof(S.tex[u])) ||
                                   S.tex_type[u] != Ssave.tex_type[u])) {
            GPUCMD_AddIncrementalWrites(base_reg[u], Ssave.tex[u], 5);
            GPUCMD_AddWrite(type_reg[u], Ssave.tex_type[u]);
        }
        memcpy(S.tex[u], Ssave.tex[u], sizeof(S.tex[u]));
        S.tex_type[u] = Ssave.tex_type[u];
        S.tex_valid[u] = Ssave.tex_valid[u];
    }
    S.tex_units = Ssave.tex_units;
    emit_tex_config(true); /* units back, texture cache cleared (the copy wrote what is sampled next) */
    S.proj_tex = Ssave.proj_tex; /* unit 0's mode bits came back with its registers */
    S.proj_req = Ssave.proj_req; /* proj_bool stays: it is what the GPU has */
    S.tcx_req = Ssave.tcx_req;
    S.vpr_req = Ssave.vpr_req;
    S.vpt_req = Ssave.vpt_req;
    S.vps_req = Ssave.vps_req;
    S.stereo_req = Ssave.stereo_req;
    S.fog_mode = Ssave.fog_mode;
    if (Ssave.fog_color_valid && (!S.fog_color_valid || S.fog_color != Ssave.fog_color))
        GPUCMD_AddWrite(GPUREG_FOG_COLOR, Ssave.fog_color);
    S.fog_color = Ssave.fog_color;
    S.fog_color_valid = Ssave.fog_color_valid;
    /* fog LUT is not touched by internal shadowDraw copies; keep S.fog_lut_valid */

    if (Ssave.effect_valid) {
        if (S.depth_color != Ssave.depth_color) {
            GPUCMD_AddWrite(GPUREG_DEPTH_COLOR_MASK, Ssave.depth_color);
            GPUCMD_AddMaskedWrite(GPUREG_GAS_DELTAZ_DEPTH, 0x8,
                                  (u32)GPU_MAKEGASDEPTHFUNC((GPU_TESTFUNC)((Ssave.depth_color >> 4) & 7)) << 24);
        }
        if (S.depth_scale != Ssave.depth_scale || S.depth_offset != Ssave.depth_offset) {
            u32 v[2] = {Ssave.depth_scale, Ssave.depth_offset};
            GPUCMD_AddWrite(GPUREG_DEPTHMAP_ENABLE, 1);
            GPUCMD_AddIncrementalWrites(GPUREG_DEPTHMAP_SCALE, v, 2);
        }
        if (S.cull != Ssave.cull)
            GPUCMD_AddWrite(GPUREG_FACECULLING_CONFIG, Ssave.cull & 3);
        if (S.alpha_test != Ssave.alpha_test)
            GPUCMD_AddWrite(GPUREG_FRAGOP_ALPHA_TEST, Ssave.alpha_test);
        if (S.blend_func != Ssave.blend_func)
            GPUCMD_AddWrite(GPUREG_BLEND_FUNC, Ssave.blend_func);
        if (S.blend_color != Ssave.blend_color)
            GPUCMD_AddWrite(GPUREG_BLEND_COLOR, Ssave.blend_color);
    }
    S.depth_color = Ssave.depth_color;
    S.depth_scale = Ssave.depth_scale;
    S.depth_offset = Ssave.depth_offset;
    S.depth_scale_f = Ssave.depth_scale_f;
    S.depth_offset_f = Ssave.depth_offset_f;
    S.depth_map_valid = Ssave.depth_map_valid;
    if (S.stencil_test != Ssave.stencil_test)
        GPUCMD_AddWrite(GPUREG_STENCIL_TEST, Ssave.stencil_test);
    if (S.stencil_op != Ssave.stencil_op)
        GPUCMD_AddWrite(GPUREG_STENCIL_OP, Ssave.stencil_op);
    S.stencil_test = Ssave.stencil_test;
    S.stencil_op = Ssave.stencil_op;
    S.cull = Ssave.cull;
    S.alpha_test = Ssave.alpha_test;
    S.blend_func = Ssave.blend_func;
    S.blend_color = Ssave.blend_color;
    S.effect_valid = Ssave.effect_valid;
}

bool pica_nocache = false;

void pica_state_snapshot(PicaStateSnapshot *out)
{
    memset(out, 0, sizeof(*out));
    memcpy(out->tev, S.tev, sizeof(S.tev));
    memcpy(out->tev_buffer, S.tev_buffer, sizeof(S.tev_buffer));
    memcpy(out->tex, S.tex, sizeof(S.tex));
    memcpy(out->tex_type, S.tex_type, sizeof(S.tex_type));
    out->tex_units = S.tex_units;
    out->depth_color = S.depth_color;
    out->cull = S.cull;
    out->alpha_test = S.alpha_test;
    out->blend_func = S.blend_func;
    out->blend_color = S.blend_color;
    out->fog_mode = S.fog_mode;
    out->fog_color = S.fog_color;
    out->target_color = S.target_valid ? (u32)(uintptr_t)S.target.color : 0;
    out->target_depth = S.target_valid ? (u32)(uintptr_t)S.target.depth : 0;
    out->target_w = S.target_valid ? S.target.width : 0;
    out->target_h = S.target_valid ? S.target.height : 0;
    out->target_fmt = S.target_valid ? (u8)S.target.color_fmt : 0;
    out->vsh_flags = (u8)((S.proj_bool ? 1 : 0) | (S.tcx_bool ? 2 : 0) | (S.vpr_bool ? 4 : 0) |
                          (S.vpt_bool ? 8 : 0) | (S.vps_bool ? 16 : 0));
    u8 defm = 0;
    for (int i = 0; i < 6; i++)
        if (S.tev_default[i])
            defm |= (u8)(1u << i);
    out->tev_default_mask = defm;
}

void pica_state_capture(PicaDrawState *out)
{
    memcpy(out->viewport, S.viewport, sizeof(S.viewport));
    out->vp_x = S.vp_x; out->vp_y = S.vp_y; out->vp_w = S.vp_w; out->vp_h = S.vp_h;
    memcpy(out->scissor, S.scissor, sizeof(S.scissor));
    out->viewport_valid = S.viewport_valid;
    out->scissor_valid = S.scissor_valid;
    out->program = S.program;
    memcpy(out->tev, S.tev, sizeof(S.tev));
    memcpy(out->tev_valid, S.tev_valid, sizeof(S.tev_valid));
    memcpy(out->tev_default, S.tev_default, sizeof(S.tev_default));
    memcpy(out->tev_buffer, S.tev_buffer, sizeof(S.tev_buffer));
    out->tev_buffer_valid = S.tev_buffer_valid;
    memcpy(out->tex, S.tex, sizeof(S.tex));
    memcpy(out->tex_type, S.tex_type, sizeof(S.tex_type));
    out->tex_units = S.tex_units;
    memcpy(out->tex_valid, S.tex_valid, sizeof(S.tex_valid));
    out->depth_color = S.depth_color;
    out->depth_scale = S.depth_scale;
    out->depth_offset = S.depth_offset;
    out->depth_scale_f = S.depth_scale_f;
    out->depth_offset_f = S.depth_offset_f;
    out->depth_map_valid = S.depth_map_valid;
    out->stencil_test = S.stencil_test;
    out->stencil_op = S.stencil_op;
    out->cull = S.cull;
    out->alpha_test = S.alpha_test;
    out->blend_func = S.blend_func;
    out->blend_color = S.blend_color;
    out->effect_valid = S.effect_valid;
    out->fog_mode = S.fog_mode;
    out->fog_color = S.fog_color;
    out->fog_color_valid = S.fog_color_valid;
    out->fog_lut_valid = S.fog_lut_valid;
    out->fog_mul = S.fog_mul;
    out->fog_off = S.fog_off;
    out->proj_req = S.proj_req;
    out->tcx_req = S.tcx_req;
    out->vpr_req = S.vpr_req;
    out->vpt_req = S.vpt_req;
    out->vps_req = S.vps_req;
    memcpy(out->tc0_u, S.tc0_u, sizeof(S.tc0_u));
    memcpy(out->tc1_u, S.tc1_u, sizeof(S.tc1_u));
    memcpy(out->vpmap_u, S.vpmap_u, sizeof(S.vpmap_u));
    memcpy(out->vpscale_u, S.vpscale_u, sizeof(S.vpscale_u));
    memcpy(out->vpoff_u, S.vpoff_u, sizeof(S.vpoff_u));
}

void pica_state_apply(const PicaDrawState *in)
{
    if (in->viewport_valid && (!S.viewport_valid || words_differ(S.viewport, in->viewport, sizeof(S.viewport)))) {
        GPUCMD_AddIncrementalWrites(GPUREG_VIEWPORT_WIDTH, (u32 *)in->viewport, 4);
        GPUCMD_AddWrite(GPUREG_VIEWPORT_XY, in->viewport[4]);
    }
    memcpy(S.viewport, in->viewport, sizeof(S.viewport));
    S.vp_x = in->vp_x; S.vp_y = in->vp_y; S.vp_w = in->vp_w; S.vp_h = in->vp_h;
    S.viewport_valid = in->viewport_valid;

    if (in->scissor_valid && (!S.scissor_valid || words_differ(S.scissor, in->scissor, sizeof(S.scissor))))
        GPUCMD_AddIncrementalWrites(GPUREG_SCISSORTEST_MODE, (u32 *)in->scissor, 3);
    memcpy(S.scissor, in->scissor, sizeof(S.scissor));
    S.scissor_valid = in->scissor_valid;

    if (in->program && in->program != S.program)
        pica_bind_program(in->program);

    for (int i = 0; i < 6; i++) {
        if (in->tev_valid[i] && (!S.tev_valid[i] || words_differ(S.tev[i], in->tev[i], sizeof(S.tev[i])))) {
            const int slot = i < 4 ? i : i + 2;
            GPUCMD_AddIncrementalWrites(GPUREG_TEXENV0_SOURCE + slot * 8, (u32 *)in->tev[i], 5);
        }
        memcpy(S.tev[i], in->tev[i], sizeof(S.tev[i]));
        S.tev_valid[i] = in->tev_valid[i];
        S.tev_default[i] = in->tev_default[i];
    }
    if (in->tev_buffer_valid &&
        (!S.tev_buffer_valid || words_differ(S.tev_buffer, in->tev_buffer, sizeof(S.tev_buffer)))) {
        GPUCMD_AddMaskedWrite(GPUREG_TEXENV_UPDATE_BUFFER, 0x7, in->tev_buffer[0]);
        GPUCMD_AddWrite(GPUREG_TEXENV_BUFFER_COLOR, in->tev_buffer[1]);
    }
    memcpy(S.tev_buffer, in->tev_buffer, sizeof(S.tev_buffer));
    S.tev_buffer_valid = in->tev_buffer_valid;

    static const u16 base_reg[3] = {GPUREG_TEXUNIT0_BORDER_COLOR, GPUREG_TEXUNIT1_BORDER_COLOR,
                                    GPUREG_TEXUNIT2_BORDER_COLOR};
    static const u16 type_reg[3] = {GPUREG_TEXUNIT0_TYPE, GPUREG_TEXUNIT1_TYPE, GPUREG_TEXUNIT2_TYPE};
    for (int u = 0; u < 3; u++) {
        if (in->tex_valid[u] && (!S.tex_valid[u] || words_differ(S.tex[u], in->tex[u], sizeof(S.tex[u])) ||
                                 S.tex_type[u] != in->tex_type[u])) {
            GPUCMD_AddIncrementalWrites(base_reg[u], (u32 *)in->tex[u], 5);
            GPUCMD_AddWrite(type_reg[u], in->tex_type[u]);
            if (u == 0)
                S.proj_tex = false; /* written with the 2D mode (else unit 0 keeps the mode it has) */
        }
        memcpy(S.tex[u], in->tex[u], sizeof(S.tex[u]));
        S.tex_type[u] = in->tex_type[u];
        S.tex_valid[u] = in->tex_valid[u];
    }
    if (S.tex_units != in->tex_units) {
        S.tex_units = in->tex_units;
        emit_tex_config(false);
    }

    if (in->fog_mode)
        pica_fog(true, in->fog_color, in->fog_mul, in->fog_off);
    else if (S.fog_mode)
        pica_fog(false, 0, 0, 0);

    if (in->effect_valid) {
        if (!S.effect_valid || S.depth_color != in->depth_color) {
            GPUCMD_AddWrite(GPUREG_DEPTH_COLOR_MASK, in->depth_color);
            GPUCMD_AddMaskedWrite(GPUREG_GAS_DELTAZ_DEPTH, 0x8,
                                  (u32)GPU_MAKEGASDEPTHFUNC((GPU_TESTFUNC)((in->depth_color >> 4) & 7)) << 24);
        }
        if (!S.depth_map_valid || S.depth_scale != in->depth_scale || S.depth_offset != in->depth_offset) {
            u32 v[2] = {in->depth_scale, in->depth_offset};
            GPUCMD_AddWrite(GPUREG_DEPTHMAP_ENABLE, 1);
            GPUCMD_AddIncrementalWrites(GPUREG_DEPTHMAP_SCALE, v, 2);
        }
        if (!S.effect_valid || S.cull != in->cull)
            GPUCMD_AddWrite(GPUREG_FACECULLING_CONFIG, in->cull & 3);
        if (!S.effect_valid || S.alpha_test != in->alpha_test)
            GPUCMD_AddWrite(GPUREG_FRAGOP_ALPHA_TEST, in->alpha_test);
        if (!S.effect_valid || S.blend_func != in->blend_func)
            GPUCMD_AddWrite(GPUREG_BLEND_FUNC, in->blend_func);
        if (!S.effect_valid || S.blend_color != in->blend_color)
            GPUCMD_AddWrite(GPUREG_BLEND_COLOR, in->blend_color);
    }
    S.depth_color = in->depth_color;
    S.depth_scale = in->depth_scale;
    S.depth_offset = in->depth_offset;
    S.depth_scale_f = in->depth_scale_f;
    S.depth_offset_f = in->depth_offset_f;
    S.depth_map_valid = in->depth_map_valid;
    if (S.stencil_test != in->stencil_test)
        GPUCMD_AddWrite(GPUREG_STENCIL_TEST, in->stencil_test);
    if (S.stencil_op != in->stencil_op)
        GPUCMD_AddWrite(GPUREG_STENCIL_OP, in->stencil_op);
    S.stencil_test = in->stencil_test;
    S.stencil_op = in->stencil_op;
    S.cull = in->cull;
    S.alpha_test = in->alpha_test;
    S.blend_func = in->blend_func;
    S.blend_color = in->blend_color;
    S.effect_valid = in->effect_valid;

    pica_projective(in->proj_req);
    pica_tc_xform(in->tcx_req, in->tc0_u, in->tc1_u);
    pica_vp_remap(in->vpr_req, in->vpmap_u);
    pica_vp_turn(in->vpt_req);
    pica_vp_snap(in->vps_req, in->vpscale_u, in->vpoff_u);
}
