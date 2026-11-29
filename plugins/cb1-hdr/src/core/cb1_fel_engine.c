/* SPDX-License-Identifier: GPL-2.0-or-later */
/* dijun XRING O1 ARM64 CB1 Dual-Layer dynamic HDR (ETSI GS CCM 001) Engine:
 *   - ETSI GS CCM 001 V1.1.1 exact integer Poly/MMR/NLQ/Annex-B Full FEL 12-bit reconstruction
 *   - Profile 5 IPT-PQ-C2 zero-lossy color round-trip & direct opponent preservation
 *   - CMv2.9 (L2) / CMv4.0 (L3+L8+L10) dynamic tone mapping (ST2094-10 / Native Clip + SOP)
 *   - AArch64 NEON accelerated P010 hardware buffer unpack/pack
 * Strictly zero abort(), zero assert(), zero fchmod(), zero emutls.
 */
#include "uniohos_cb1_hdr.h"
#include "dvbridge_metadata_bounds.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

static inline int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline double clamp_f64(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Exact floor right-shift matching Python/ETSI two's-complement arithmetic shift */
static inline __int128 ashr_i128(__int128 v, unsigned bits)
{
    if (bits == 0) {
        return v;
    }
    if (bits >= 127) {
        return v < 0 ? -1 : 0;
    }
    if (v >= 0) {
        return v >> bits;
    }
    unsigned __int128 mag = (unsigned __int128)(-(v + 1)) + 1u;
    unsigned __int128 mask = ((unsigned __int128)1u << bits) - 1u;
    unsigned __int128 q = (mag + mask) >> bits;
    return -((__int128)q);
}

static inline int32_t ashr_i32(int32_t v, unsigned bits)
{
    if (bits == 0) {
        return v;
    }
    if (v >= 0) {
        return v >> bits;
    }
    uint32_t mag = (uint32_t)(-(v + 1)) + 1u;
    uint32_t mask = (1u << bits) - 1u;
    return -(int32_t)((mag + mask) >> bits);
}

const char *dijun_cb1_version_tag(void)
{
    return UNIOHOS_CB1_HDR_TAG;
}

const char *dijun_cb1_engine_string(void)
{
    return cb1_engine_version();
}

/* ETSI GS CCM 001 V1.1.1 clause 5.4.2 exact integer reshaper */
uint16_t dijun_cb1_reshape_component(const struct pl_cb1_dovi_reference *ref,
                                     int component,
                                     const uint16_t bl_codes[3])
{
    if (!ref || component < 0 || component > 2 || !bl_codes ||
        (ref->bl_depth != 8 && ref->bl_depth != 10) || ref->denom > 23) {
        return 0;
    }

    uint32_t s[3];
    for (int c = 0; c < 3; c++) {
        const struct pl_cb1_dovi_component *cc = &ref->comp[c];
        if (cc->num_pivots < 2 || cc->num_pivots > 9) {
            return 0;
        }
        uint16_t lo = cc->pivots[0];
        uint16_t hi = cc->pivots[cc->num_pivots - 1];
        uint16_t v = bl_codes[c];
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        s[c] = v;
    }

    const struct pl_cb1_dovi_component *comp = &ref->comp[component];
    int piece = comp->num_pivots - 2;
    for (int p = 0; p + 1 < comp->num_pivots; p++) {
        if (s[component] < comp->pivots[p + 1]) {
            piece = p;
            break;
        }
    }

    const unsigned depth = ref->bl_depth;
    const unsigned order = comp->order[piece];
    __int128 total = 0;

    if (comp->method[piece] == AV_DOVI_MAPPING_POLYNOMIAL) {
        uint32_t sc = s[component];
        if (order <= 2) {
            total += (__int128)comp->poly[piece][0] * ((__int128)1 << 20);
            if (order >= 1) {
                uint64_t t1 = (uint64_t)sc << (20u - depth);
                total += (__int128)comp->poly[piece][1] * (__int128)t1;
            }
            if (order >= 2) {
                uint64_t t2 = ((uint64_t)sc * (uint64_t)sc) << (20u - 2u * depth);
                total += (__int128)comp->poly[piece][2] * (__int128)t2;
            }
        }
    } else if (comp->method[piece] == AV_DOVI_MAPPING_MMR && order >= 1 && order <= 3) {
        uint64_t a = s[0], b = s[1], c = s[2];
        uint64_t t1[7];
        t1[0] = a << (20u - depth);
        t1[1] = b << (20u - depth);
        t1[2] = c << (20u - depth);
        t1[3] = (a * b) << (20u - 2u * depth);
        t1[4] = (a * c) << (20u - 2u * depth);
        t1[5] = (b * c) << (20u - 2u * depth);
        t1[6] = (t1[3] * t1[2]) >> 20u;

        total = (__int128)comp->constant[piece] * ((__int128)1 << 20);
        for (int j = 0; j < 7; j++) {
            total += (__int128)comp->mmr[piece][0][j] * (__int128)t1[j];
        }
        if (order >= 2) {
            uint64_t t2[7];
            for (int j = 0; j < 7; j++) {
                t2[j] = (t1[j] * t1[j]) >> 20u;
                total += (__int128)comp->mmr[piece][1][j] * (__int128)t2[j];
            }
            if (order >= 3) {
                for (int j = 0; j < 7; j++) {
                    uint64_t t3 = (t1[j] * t2[j]) >> 20u;
                    total += (__int128)comp->mmr[piece][2][j] * (__int128)t3;
                }
            }
        }
    }

    if (total <= 0) {
        return 0;
    }
    __int128 mapped = total >> (4u + ref->denom);
    if (mapped > 65535) {
        mapped = 65535;
    }
    return (uint16_t)mapped;
}

/* ETSI GS CCM 001 V1.1.1 clause 5.4.3 LINEAR_DZ NLQ residual */
int32_t dijun_cb1_nlq_residual(const struct pl_cb1_dovi_reference *ref,
                               int component,
                               uint16_t el_code)
{
    if (!ref || !ref->residual || component < 0 || component > 2 ||
        (ref->el_depth != 8 && ref->el_depth != 10)) {
        return 0;
    }
    const int64_t delta = (int64_t)el_code - (int64_t)ref->nlq[component].offset;
    if (delta == 0) {
        return 0;
    }
    const int64_t sign = (delta < 0) ? -1 : 1;
    const unsigned s10 = 10u - ref->el_depth;
    const unsigned s11 = 11u - ref->el_depth;
    const __int128 scaled = (__int128)(2 * delta - sign) * ((__int128)1 << s10);
    __int128 total = scaled * (__int128)ref->nlq[component].slope +
                     ((__int128)ref->nlq[component].threshold * ((__int128)1 << s11)) * sign;
    const __int128 bound = (__int128)ref->nlq[component].maximum * ((__int128)1 << s11);
    if (total < -bound) total = -bound;
    if (total >  bound) total =  bound;

    const int shift_bits = (int)ref->denom - 5 - (int)ref->el_depth;
    __int128 shifted = (shift_bits >= 0) ? ashr_i128(total, (unsigned)shift_bits)
                                         : (total * ((__int128)1 << (unsigned)(-shift_bits)));
    if (shifted < -65535) shifted = -65535;
    if (shifted >  65535) shifted =  65535;
    return (int32_t)shifted;
}

uint16_t dijun_cb1_reconstruct_sample(uint16_t prediction,
                                      int32_t residual,
                                      uint8_t output_depth)
{
    if (output_depth != 10 && output_depth != 12) {
        return 0;
    }
    const int32_t round_bias = 1 << (15 - output_depth);
    const int32_t shift_bits = 16 - output_depth;
    const int32_t max_code   = (1 << output_depth) - 1;
    int32_t h = ashr_i32((int32_t)prediction + residual + round_bias, (unsigned)shift_bits);
    return (uint16_t)clamp_i32(h, 0, max_code);
}

static inline int32_t sample_clamped(const uint16_t *plane, int w, int h, int x, int y)
{
    if (x < 0) x = 0; else if (x >= w) x = w - 1;
    if (y < 0) y = 0; else if (y >= h) y = h - 1;
    return (int32_t)plane[(size_t)y * (size_t)w + (size_t)x];
}

/* Annex B EL 2x vertical + 2x horizontal separable enlargement */
static uint16_t *enlarge_el_plane(const uint16_t *src, uint32_t sw, uint32_t sh, bool is_chroma)
{
    const uint32_t dw = sw * 2u;
    const uint32_t dh = sh * 2u;
    uint16_t *vert = (uint16_t *)calloc((size_t)sw * (size_t)dh, sizeof(uint16_t));
    uint16_t *out  = (uint16_t *)calloc((size_t)dw * (size_t)dh, sizeof(uint16_t));
    if (!vert || !out) {
        free(vert);
        free(out);
        return NULL;
    }

    for (uint32_t y = 0; y < dh; y++) {
        int base_y = (int)(y >> 1);
        int odd = (int)(y & 1u);
        for (uint32_t x = 0; x < sw; x++) {
            int32_t acc;
            int32_t val;
            if (is_chroma) {
                if (!odd) {
                    acc = 64 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y - 1) +
                          192 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y);
                } else {
                    acc = 192 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y) +
                          64 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y + 1);
                }
                val = clamp_i32(ashr_i32(acc + 128, 8), 0, 65535);
            } else {
                if (!odd) {
                    acc = -3 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y - 2) +
                          29 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y - 1) +
                         111 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y) -
                           9 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y + 1);
                } else {
                    acc = -9 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y - 1) +
                         111 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y) +
                          29 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y + 1) -
                           3 * sample_clamped(src, (int)sw, (int)sh, (int)x, base_y + 2);
                }
                val = clamp_i32(ashr_i32(acc + 64, 7), 0, 65535);
            }
            vert[(size_t)y * (size_t)sw + (size_t)x] = (uint16_t)val;
        }
    }

    static const int32_t h_weights[8] = { 22, 94, -524, 2456, 2456, -524, 94, 22 };
    for (uint32_t y = 0; y < dh; y++) {
        for (uint32_t x = 0; x < dw; x++) {
            int base_x = (int)(x >> 1);
            if ((x & 1u) == 0u) {
                out[(size_t)y * (size_t)dw + (size_t)x] = vert[(size_t)y * (size_t)sw + (size_t)base_x];
            } else {
                int32_t acc = 0;
                for (int t = 0; t < 8; t++) {
                    acc += h_weights[t] * sample_clamped(vert, (int)sw, (int)dh, base_x + t - 3, (int)y);
                }
                out[(size_t)y * (size_t)dw + (size_t)x] = (uint16_t)clamp_i32(ashr_i32(acc + 2048, 12), 0, 65535);
            }
        }
    }

    free(vert);
    return out;
}

/* Full Profile 7 FEL / MEL / Profile 8 / Profile 5 4:2:0 -> 12-bit 4:2:2 reconstruction */
bool dijun_cb1_reconstruct_fel_frame(const AVDOVIMetadata *metadata,
                                     size_t metadata_bytes,
                                     const dijun_hdr_frame_420_t *bl,
                                     const dijun_hdr_frame_420_t *el,
                                     dijun_hdr_reconstructed_422_t *out)
{
    if (!metadata || !bl || !out || !bl->y || !bl->cb || !bl->cr ||
        !out->y || !out->cb || !out->cr) {
        return false;
    }
    if (bl->width < 2 || bl->height < 2 || (bl->width & 1u) || (bl->height & 1u)) {
        return false;
    }
    if (out->width != bl->width || out->height != bl->height) {
        return false;
    }

    struct pl_cb1_dovi_reference ref;
    bool paired = (el != NULL && el->y != NULL && el->cb != NULL && el->cr != NULL);
    if (cb1_master_reference_map(&ref, metadata, metadata_bytes, paired) != CB1_MASTER_READY) {
        return false;
    }
    if (bl->bit_depth != ref.bl_depth) {
        return false;
    }

    const uint32_t w  = bl->width;
    const uint32_t h  = bl->height;
    const uint32_t cw = w >> 1;
    const uint32_t ch = h >> 1;
    const uint8_t  out_depth = ref.output_depth;
    const int32_t  out_max   = (1 << out_depth) - 1;

    uint16_t *el_y_up  = NULL;
    uint16_t *el_cb_up = NULL;
    uint16_t *el_cr_up = NULL;
    const uint16_t *el_y_use  = NULL;
    const uint16_t *el_cb_use = NULL;
    const uint16_t *el_cr_use = NULL;

    if (ref.residual) {
        if (!paired || el->bit_depth != ref.el_depth || el->chroma_loc != bl->chroma_loc) {
            return false;
        }
        const AVDOVIRpuDataHeader *hdr = av_dovi_get_header(metadata);
        const uint32_t expected_scale = hdr->el_spatial_resampling_filter_flag ? 2u : 1u;
        if (el->width * expected_scale != w || el->height * expected_scale != h) {
            return false;
        }
        if (expected_scale == 2u) {
            el_y_up  = enlarge_el_plane(el->y,  el->width,      el->height,      false);
            el_cb_up = enlarge_el_plane(el->cb, el->width >> 1, el->height >> 1, true);
            el_cr_up = enlarge_el_plane(el->cr, el->width >> 1, el->height >> 1, true);
            if (!el_y_up || !el_cb_up || !el_cr_up) {
                free(el_y_up); free(el_cb_up); free(el_cr_up);
                return false;
            }
            el_y_use  = el_y_up;
            el_cb_use = el_cb_up;
            el_cr_use = el_cr_up;
        } else {
            el_y_use  = el->y;
            el_cb_use = el->cb;
            el_cr_use = el->cr;
        }
    }

    /* Step 1: Reconstruct Luma on full W x H grid */
    for (uint32_t y = 0; y < h; y++) {
        uint32_t cy = y >> 1;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t cx = x >> 1;
            uint16_t bl_triplet[3] = {
                bl->y[(size_t)y * w + x],
                bl->cb[(size_t)cy * cw + cx],
                bl->cr[(size_t)cy * cw + cx]
            };
            uint16_t pred = dijun_cb1_reshape_component(&ref, 0, bl_triplet);
            int32_t  res  = ref.residual ? dijun_cb1_nlq_residual(&ref, 0, el_y_use[(size_t)y * w + x]) : 0;
            out->y[(size_t)y * w + x] = dijun_cb1_reconstruct_sample(pred, res, out_depth);
        }
    }

    /* Step 2: Reconstruct Chroma on 4:2:0 (W/2 x H/2) grid using MMR reduced BL luma */
    uint16_t *cb420 = (uint16_t *)calloc((size_t)cw * (size_t)ch, sizeof(uint16_t));
    uint16_t *cr420 = (uint16_t *)calloc((size_t)cw * (size_t)ch, sizeof(uint16_t));
    if (!cb420 || !cr420) {
        free(cb420); free(cr420);
        free(el_y_up); free(el_cb_up); free(el_cr_up);
        return false;
    }

    for (uint32_t cy = 0; cy < ch; cy++) {
        int r0 = (int)(2u * cy);
        int r1 = r0 + 1;
        for (uint32_t cx = 0; cx < cw; cx++) {
            int bx = (int)(2u * cx);
            int32_t a = (sample_clamped(bl->y, (int)w, (int)h, bx - 1, r0) +
                         2 * sample_clamped(bl->y, (int)w, (int)h, bx, r0) +
                         sample_clamped(bl->y, (int)w, (int)h, bx + 1, r0) + 2) >> 2;
            int32_t b = (sample_clamped(bl->y, (int)w, (int)h, bx - 1, r1) +
                         2 * sample_clamped(bl->y, (int)w, (int)h, bx, r1) +
                         sample_clamped(bl->y, (int)w, (int)h, bx + 1, r1) + 2) >> 2;
            uint16_t reduced_y = (uint16_t)((a + b + 1) >> 1);
            uint16_t bl_triplet[3] = {
                reduced_y,
                bl->cb[(size_t)cy * cw + cx],
                bl->cr[(size_t)cy * cw + cx]
            };

            uint16_t pred_cb = dijun_cb1_reshape_component(&ref, 1, bl_triplet);
            int32_t  res_cb  = ref.residual ? dijun_cb1_nlq_residual(&ref, 1, el_cb_use[(size_t)cy * cw + cx]) : 0;
            cb420[(size_t)cy * cw + cx] = dijun_cb1_reconstruct_sample(pred_cb, res_cb, out_depth);

            uint16_t pred_cr = dijun_cb1_reshape_component(&ref, 2, bl_triplet);
            int32_t  res_cr  = ref.residual ? dijun_cb1_nlq_residual(&ref, 2, el_cr_use[(size_t)cy * cw + cx]) : 0;
            cr420[(size_t)cy * cw + cx] = dijun_cb1_reconstruct_sample(pred_cr, res_cr, out_depth);
        }
    }

    /* Step 3: Annex B vertical 4:2:0 -> 4:2:2 chroma resampling (Left 6-tap / Top-Left 8-tap) */
    static const int32_t left_w[2][6] = {
        { 2, -12,  65, 222, -25, 4 },
        { 4, -25, 222,  65, -12, 2 }
    };
    static const int32_t tl_half_w[8] = { 22, 94, -524, 2456, 2456, -524, 94, 22 };

    for (uint32_t y = 0; y < h; y++) {
        int base_y = (int)(y >> 1);
        int phase  = (int)(y & 1u);
        for (uint32_t cx = 0; cx < cw; cx++) {
            int32_t acc_cb = 0, acc_cr = 0;
            if (bl->chroma_loc == DIJUN_CHROMA_TOP_LEFT) {
                if (phase == 0) {
                    acc_cb = sample_clamped(cb420, (int)cw, (int)ch, (int)cx, base_y);
                    acc_cr = sample_clamped(cr420, (int)cw, (int)ch, (int)cx, base_y);
                } else {
                    for (int t = 0; t < 8; t++) {
                        acc_cb += tl_half_w[t] * sample_clamped(cb420, (int)cw, (int)ch, (int)cx, base_y + t - 3);
                        acc_cr += tl_half_w[t] * sample_clamped(cr420, (int)cw, (int)ch, (int)cx, base_y + t - 3);
                    }
                    acc_cb = ashr_i32(acc_cb + 2048, 12);
                    acc_cr = ashr_i32(acc_cr + 2048, 12);
                }
            } else {
                for (int t = 0; t < 6; t++) {
                    int oy = base_y + t - 3 + phase;
                    acc_cb += left_w[phase][t] * sample_clamped(cb420, (int)cw, (int)ch, (int)cx, oy);
                    acc_cr += left_w[phase][t] * sample_clamped(cr420, (int)cw, (int)ch, (int)cx, oy);
                }
                acc_cb = ashr_i32(acc_cb + 128, 8);
                acc_cr = ashr_i32(acc_cr + 128, 8);
            }
            out->cb[(size_t)y * cw + cx] = (uint16_t)clamp_i32(acc_cb, 0, out_max);
            out->cr[(size_t)y * cw + cx] = (uint16_t)clamp_i32(acc_cr, 0, out_max);
        }
    }

    out->bit_depth = out_depth;
    out->is_profile5_ipt = (av_dovi_get_header(metadata)->vdr_rpu_profile == 0 &&
                            av_dovi_get_header(metadata)->bl_video_full_range_flag != 0);
    out->is_profile84_hlg_converted = false;

    free(cb420);
    free(cr420);
    free(el_y_up);
    free(el_cb_up);
    free(el_cr_up);
    return true;
}

/* ---- P010 Hardware Buffer Unpack / Pack (with AArch64 NEON fast-path) ---- */

bool dijun_cb1_unpack_p010(const uint16_t *p010_y,
                           const uint16_t *p010_uv,
                           uint32_t width,
                           uint32_t height,
                           uint16_t *out_y,
                           uint16_t *out_cb,
                           uint16_t *out_cr)
{
    if (!p010_y || !p010_uv || !out_y || !out_cb || !out_cr ||
        width < 2 || height < 2 || (width & 1u) || (height & 1u)) {
        return false;
    }
    const size_t npix = (size_t)width * (size_t)height;
    size_t i = 0;
#if defined(__aarch64__)
    for (; i + 8 <= npix; i += 8) {
        uint16x8_t v = vld1q_u16(p010_y + i);
        vst1q_u16(out_y + i, vshrq_n_u16(v, 6));
    }
#endif
    for (; i < npix; i++) {
        out_y[i] = (uint16_t)(p010_y[i] >> 6);
    }

    const size_t nchroma = (size_t)(width >> 1) * (size_t)(height >> 1);
    size_t c = 0;
#if defined(__aarch64__)
    for (; c + 8 <= nchroma; c += 8) {
        uint16x8x2_t uv = vld2q_u16(p010_uv + 2u * c);
        vst1q_u16(out_cb + c, vshrq_n_u16(uv.val[0], 6));
        vst1q_u16(out_cr + c, vshrq_n_u16(uv.val[1], 6));
    }
#endif
    for (; c < nchroma; c++) {
        out_cb[c] = (uint16_t)(p010_uv[2u * c] >> 6);
        out_cr[c] = (uint16_t)(p010_uv[2u * c + 1u] >> 6);
    }
    return true;
}

bool dijun_cb1_pack_p010(const uint16_t *y10,
                         const uint16_t *cb10,
                         const uint16_t *cr10,
                         uint32_t width,
                         uint32_t height,
                         uint16_t *p010_y,
                         uint16_t *p010_uv)
{
    if (!y10 || !cb10 || !cr10 || !p010_y || !p010_uv ||
        width < 2 || height < 2 || (width & 1u) || (height & 1u)) {
        return false;
    }
    const size_t npix = (size_t)width * (size_t)height;
    size_t i = 0;
#if defined(__aarch64__)
    uint16x8_t mask10 = vdupq_n_u16(0x03FFu);
    for (; i + 8 <= npix; i += 8) {
        uint16x8_t v = vminq_u16(vld1q_u16(y10 + i), mask10);
        vst1q_u16(p010_y + i, vshlq_n_u16(v, 6));
    }
#endif
    for (; i < npix; i++) {
        uint16_t v = y10[i] > 1023u ? 1023u : y10[i];
        p010_y[i] = (uint16_t)(v << 6);
    }

    const size_t nchroma = (size_t)(width >> 1) * (size_t)(height >> 1);
    size_t c = 0;
#if defined(__aarch64__)
    for (; c + 8 <= nchroma; c += 8) {
        uint16x8x2_t uv;
        uv.val[0] = vshlq_n_u16(vminq_u16(vld1q_u16(cb10 + c), mask10), 6);
        uv.val[1] = vshlq_n_u16(vminq_u16(vld1q_u16(cr10 + c), mask10), 6);
        vst2q_u16(p010_uv + 2u * c, uv);
    }
#endif
    for (; c < nchroma; c++) {
        uint16_t u = cb10[c] > 1023u ? 1023u : cb10[c];
        uint16_t v = cr10[c] > 1023u ? 1023u : cr10[c];
        p010_uv[2u * c]      = (uint16_t)(u << 6);
        p010_uv[2u * c + 1u] = (uint16_t)(v << 6);
    }
    return true;
}

/* ---- Profile 5 IPT-PQ-C2 Zero-Lossy Round-Trip ---- */

static bool mat3_invert(double inv[9], const double a[9])
{
    double d = a[0] * (a[4] * a[8] - a[5] * a[7]) -
               a[1] * (a[3] * a[8] - a[5] * a[6]) +
               a[2] * (a[3] * a[7] - a[4] * a[6]);
    if (!isfinite(d) || fabs(d) < 1e-12) {
        return false;
    }
    inv[0] = (a[4] * a[8] - a[5] * a[7]) / d;
    inv[1] = (a[2] * a[7] - a[1] * a[8]) / d;
    inv[2] = (a[1] * a[5] - a[2] * a[4]) / d;
    inv[3] = (a[5] * a[6] - a[3] * a[8]) / d;
    inv[4] = (a[0] * a[8] - a[2] * a[6]) / d;
    inv[5] = (a[2] * a[3] - a[0] * a[5]) / d;
    inv[6] = (a[3] * a[7] - a[4] * a[6]) / d;
    inv[7] = (a[1] * a[6] - a[0] * a[7]) / d;
    inv[8] = (a[0] * a[4] - a[1] * a[3]) / d;
    return true;
}

static double st2084_eotf(double pq)
{
    static const double m1 = 2610.0 / 16384.0;
    static const double m2 = 2523.0 / 32.0;
    static const double c1 = 3424.0 / 4096.0;
    static const double c2 = 2413.0 / 128.0;
    static const double c3 = 2392.0 / 128.0;
    pq = clamp_f64(pq, 0.0, 1.0);
    double p = pow(pq, 1.0 / m2);
    double num = fmax(p - c1, 0.0);
    double den = fmax(c2 - c3 * p, 1e-15);
    return pow(num / den, 1.0 / m1);
}

static double st2084_oetf(double lin)
{
    static const double m1 = 2610.0 / 16384.0;
    static const double m2 = 2523.0 / 32.0;
    static const double c1 = 3424.0 / 4096.0;
    static const double c2 = 2413.0 / 128.0;
    static const double c3 = 2392.0 / 128.0;
    lin = clamp_f64(lin, 0.0, 1.0);
    double p = pow(lin, m1);
    return pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
}

bool dijun_cb1_profile5_ipt_roundtrip(const AVDOVIMetadata *metadata,
                                      size_t metadata_bytes,
                                      const double ipt_in[3],
                                      double ipt_out[3],
                                      double *max_abs_err)
{
    if (!metadata || !ipt_in || !ipt_out || !dvbridge_metadata_bounds(metadata, metadata_bytes)) {
        return false;
    }
    const AVDOVIColorMetadata *c = av_dovi_get_color(metadata);
    double ycc2rgb[9], rgb2lms[9], inv_ycc2rgb[9], inv_rgb2lms[9], offset[3];
    for (int i = 0; i < 9; i++) {
        if (c->ycc_to_rgb_matrix[i].den <= 0 || c->rgb_to_lms_matrix[i].den <= 0) {
            return false;
        }
        ycc2rgb[i] = av_q2d(c->ycc_to_rgb_matrix[i]);
        rgb2lms[i] = av_q2d(c->rgb_to_lms_matrix[i]);
    }
    for (int i = 0; i < 3; i++) {
        if (c->ycc_to_rgb_offset[i].den <= 0) {
            return false;
        }
        offset[i] = av_q2d(c->ycc_to_rgb_offset[i]);
    }
    if (!mat3_invert(inv_ycc2rgb, ycc2rgb) || !mat3_invert(inv_rgb2lms, rgb2lms)) {
        return false;
    }

    /* Forward IPT-PQ-C2 -> LMS_PQ -> LMS_lin -> RGB_lin */
    double lms_pq[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            lms_pq[i] += ycc2rgb[3 * i + j] * (ipt_in[j] - offset[j]);
        }
    }
    double lms_lin[3];
    for (int i = 0; i < 3; i++) {
        lms_lin[i] = st2084_eotf(lms_pq[i]);
    }
    double rgb_lin[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            rgb_lin[i] += rgb2lms[3 * i + j] * lms_lin[j];
        }
    }

    /* Inverse RGB_lin -> LMS_lin -> LMS_PQ -> IPT-PQ-C2 */
    double lms_lin_rec[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            lms_lin_rec[i] += inv_rgb2lms[3 * i + j] * rgb_lin[j];
        }
    }
    double lms_pq_rec[3];
    for (int i = 0; i < 3; i++) {
        lms_pq_rec[i] = st2084_oetf(lms_lin_rec[i]);
    }
    double worst = 0.0;
    for (int i = 0; i < 3; i++) {
        double v = offset[i];
        for (int j = 0; j < 3; j++) {
            v += inv_ycc2rgb[3 * i + j] * lms_pq_rec[j];
        }
        ipt_out[i] = v;
        double e = fabs(v - ipt_in[i]);
        if (e > worst) {
            worst = e;
        }
    }
    if (max_abs_err) {
        *max_abs_err = worst;
    }
    return true;
}

/* ---- CMv2.9 (L2) + CMv4.0 (L3+L8) Dynamic Tone Mapping (CB1/docs/ALGORITHMS.md) ---- */

static double cb1_sop_curve(double q, double pq_black, double pq_target,
                            double s, double o, double g)
{
    double span = pq_target - pq_black;
    if (span <= 1e-9) {
        return q;
    }
    double x = clamp_f64((q - pq_black) / span, 0.0, 1.0);
    double omx = 1.0 - x;
    double fx = x + (x * x * omx * omx) * (o * omx + s * x - 4.0 * g * x * omx);
    return pq_black + span * clamp_f64(fx, 0.0, 1.0);
}

/* ST 2094-10 rational roll-off curve when scene_max > target_peak; native clip otherwise */
static double cb1_st2094_10_map(double q, double pq_black, double pq_target,
                                double pq_scene_max, double pq_scene_avg)
{
    if (pq_scene_max <= pq_target + 1e-6) {
        return clamp_f64(q, pq_black, pq_target);
    }
    double ks = clamp_f64(1.5 * pq_target - 0.5 * pq_scene_max,
                          pq_black + 0.1 * (pq_target - pq_black),
                          pq_target - 0.05 * (pq_target - pq_black));
    if (pq_scene_avg > pq_black && pq_scene_avg < pq_target) {
        ks = clamp_f64(0.5 * ks + 0.5 * pq_scene_avg, pq_black + 0.05, pq_target - 0.02);
    }
    if (q <= ks) {
        return fmax(q, pq_black);
    }
    double denom = fmax(pq_scene_max - ks, 1e-6);
    double t = clamp_f64((q - ks) / denom, 0.0, 1.0);
    double t2 = t * t;
    double t3 = t2 * t;
    double h00 =  2.0 * t3 - 3.0 * t2 + 1.0;
    double h10 =        t3 - 2.0 * t2 + t;
    double h01 = -2.0 * t3 + 3.0 * t2;
    double mapped = h00 * ks + h10 * denom + h01 * pq_target;
    return clamp_f64(mapped, pq_black, pq_target);
}

bool dijun_cb1_cmv4_tonemap_rgb(const AVDOVIMetadata *metadata,
                                size_t metadata_bytes,
                                const dijun_hdr_tonemap_cfg_t *cfg,
                                const double pq_rgb_in[3],
                                double pq_rgb_out[3],
                                bool *cmv40_used)
{
    if (!metadata || !cfg || !pq_rgb_in || !pq_rgb_out ||
        !dvbridge_metadata_bounds(metadata, metadata_bytes) ||
        !isfinite(cfg->target_peak_nits) || cfg->target_peak_nits < 50.0 ||
        cfg->target_peak_nits > 10000.0 || cfg->target_black_nits < 0.0) {
        return false;
    }

    const AVDOVIColorMetadata *color = av_dovi_get_color(metadata);
    double scene_max_pq = (double)color->source_max_pq / 4095.0;
    double scene_avg_pq = scene_max_pq * 0.45;
    const AVDOVIDmData *l1 = av_dovi_find_level(metadata, 1);
    const AVDOVIDmData *l3 = av_dovi_find_level(metadata, 3);
    if (l1 && l1->l1.max_pq <= 4095u && l1->l1.min_pq <= l1->l1.avg_pq && l1->l1.avg_pq <= l1->l1.max_pq) {
        double max_code = (double)l1->l1.max_pq;
        double avg_code = (double)l1->l1.avg_pq;
        if (cfg->enable_cmv40_l3_l8 && l3) {
            /* CB1 ALGORITHMS.md: Effective L1 applies normalized L3 once */
            max_code = clamp_f64(max_code + ((double)l3->l3.max_pq_offset - 2048.0) * 4095.0 / 2048.0, 0.0, 4095.0);
            avg_code = clamp_f64(avg_code + ((double)l3->l3.avg_pq_offset - 2048.0) * 4095.0 / 2048.0, 0.0, max_code);
        }
        scene_max_pq = max_code / 4095.0;
        scene_avg_pq = avg_code / 4095.0;
    }

    double pq_target = st2084_oetf(cfg->target_peak_nits / 10000.0);
    double pq_black  = cfg->target_black_nits > 0.0 ? st2084_oetf(cfg->target_black_nits / 10000.0) : 0.0;

    /* Extract CMv4.0 L8 or CMv2.9 L2 SOP trim controls */
    double trim_s = 0.0, trim_o = 0.0, trim_g = 0.0;
    bool used_cm4 = false;
    if (cfg->enable_cmv40_l3_l8) {
        const AVDOVIDmData *l8 = av_dovi_find_level(metadata, 8);
        if (l8) {
            trim_s = ((double)l8->l8.trim_slope  - 2048.0) / 2048.0;
            trim_o = ((double)l8->l8.trim_offset - 2048.0) / 2048.0;
            trim_g = ((double)l8->l8.trim_power  - 2048.0) / 2048.0;
            used_cm4 = true;
        } else if (l3 || av_dovi_find_level(metadata, 254)) {
            used_cm4 = true;
        }
    }
    if (!used_cm4 && cfg->enable_cmv29_l2) {
        const AVDOVIDmData *best_l2 = NULL;
        double best_dist = 1e9;
        for (int i = 0; i < metadata->num_ext_blocks; i++) {
            const AVDOVIDmData *ext = av_dovi_get_ext(metadata, i);
            if (ext->level != 2) continue;
            double d = fabs((double)ext->l2.target_max_pq / 4095.0 - pq_target);
            if (d < best_dist) {
                best_dist = d;
                best_l2 = ext;
            }
        }
        if (best_l2) {
            trim_s = ((double)best_l2->l2.trim_slope  - 2048.0) / 2048.0;
            trim_o = ((double)best_l2->l2.trim_offset - 2048.0) / 2048.0;
            trim_g = ((double)best_l2->l2.trim_power  - 2048.0) / 2048.0;
        }
    }

    /* BT.2020 luminance-preserving tone mapping */
    double lin_in[3];
    for (int i = 0; i < 3; i++) {
        lin_in[i] = st2084_eotf(pq_rgb_in[i]);
    }
    double y_lin = 0.262700212011267 * lin_in[0] +
                   0.677998071518871 * lin_in[1] +
                   0.059301716469862 * lin_in[2];
    if (y_lin <= 1e-12) {
        pq_rgb_out[0] = pq_rgb_out[1] = pq_rgb_out[2] = pq_black;
    } else {
        double y_pq = st2084_oetf(y_lin);
        double y_mapped_pq = cb1_st2094_10_map(y_pq, pq_black, pq_target, scene_max_pq, scene_avg_pq);
        if (fabs(trim_s) > 1e-9 || fabs(trim_o) > 1e-9 || fabs(trim_g) > 1e-9) {
            y_mapped_pq = cb1_sop_curve(y_mapped_pq, pq_black, pq_target, trim_s, trim_o, trim_g);
        }
        double y_mapped_lin = st2084_eotf(y_mapped_pq);
        double gain = y_mapped_lin / y_lin;
        double peak_lin = cfg->target_peak_nits / 10000.0;
        for (int i = 0; i < 3; i++) {
            double c_lin = clamp_f64(lin_in[i] * gain, 0.0, peak_lin);
            pq_rgb_out[i] = clamp_f64(st2084_oetf(c_lin), pq_black, pq_target);
        }
    }

    if (cmv40_used) {
        *cmv40_used = used_cm4;
    }
    return true;
}

/* ---- Profile 8.4 ITU-R BT.2100 ARIB STD-B67 HLG + System Gamma OOTF -> ST.2084 PQ ---- */

static double arib_b67_inv_oetf(double e_prime)
{
    static const double a = 0.17883277;
    static const double b = 0.28466892; /* 1 - 4a */
    static const double c = 0.55991072952956202; /* 0.5 - a * ln(4a) */
    double v = clamp_f64(e_prime, 0.0, 1.0);
    if (v <= 0.5) {
        return (v * v) / 3.0;
    }
    return (exp((v - c) / a) + b) / 12.0;
}

bool dijun_cb1_hlg_to_pq_rgb(const double hlg_rgb[3],
                             double nominal_peak_nits,
                             double pq_rgb_out[3])
{
    if (!hlg_rgb || !pq_rgb_out || !isfinite(nominal_peak_nits) ||
        nominal_peak_nits < 100.0 || nominal_peak_nits > 10000.0) {
        return false;
    }
    double scene_rgb[3];
    for (int i = 0; i < 3; i++) {
        scene_rgb[i] = arib_b67_inv_oetf(hlg_rgb[i]);
    }
    double ys = 0.2627 * scene_rgb[0] + 0.6780 * scene_rgb[1] + 0.0593 * scene_rgb[2];
    double gamma = 1.2 + 0.42 * log10(nominal_peak_nits / 1000.0);
    double ootf_gain = (ys > 1e-12) ? pow(ys, gamma - 1.0) : 0.0;
    double norm_lw = nominal_peak_nits / 10000.0;
    for (int i = 0; i < 3; i++) {
        double fd = clamp_f64(norm_lw * ootf_gain * scene_rgb[i], 0.0, 1.0);
        pq_rgb_out[i] = st2084_oetf(fd);
    }
    return true;
}

static bool is_identity_hlg_compat_curve(const AVDOVIMetadata *m)
{
    const AVDOVIRpuDataHeader *hdr = av_dovi_get_header(m);
    const AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    if (hdr->vdr_rpu_profile != 2u || hdr->ext_mapping_idc_0_4 != 4u) {
        return false;
    }
    const int64_t unit = (int64_t)1 << hdr->coef_log2_denom;
    for (int c = 0; c < 3; c++) {
        const AVDOVIReshapingCurve *cv = &map->curves[c];
        if (cv->num_pivots != 2u || cv->mapping_idc[0] != AV_DOVI_MAPPING_POLYNOMIAL ||
            cv->poly_order[0] != 1u || cv->poly_coef[0][0] != 0 || cv->poly_coef[0][1] != unit) {
            return false;
        }
    }
    return true;
}

bool dijun_cb1_reconstruct_profile_frame(const AVDOVIMetadata *metadata,
                                         size_t metadata_bytes,
                                         dijun_hdr_profile_t profile_hint,
                                         const dijun_hdr_frame_420_t *bl,
                                         const dijun_hdr_frame_420_t *el,
                                         dijun_hdr_reconstructed_422_t *out)
{
    if (!metadata || !bl || !out || !dvbridge_metadata_bounds(metadata, metadata_bytes)) {
        return false;
    }
    dijun_hdr_profile_t prof = (profile_hint != DIJUN_HDR_PROFILE_UNKNOWN)
                                    ? profile_hint
                                    : dijun_cb1_detect_profile(metadata, metadata_bytes);

    /* Profile 8.4 fallback compatibility: when RPU curve is unreshaped identity over HLG BL,
     * convert 10-bit limited-range BT.2020 NCL HLG -> ARIB STD-B67 + OOTF(1000 nits) -> 12-bit PQ 4:2:2.
     * When Profile 8.4 RPU carries active HLG->PQ reshaping curves, ETSI reshaper handles it directly! */
    if (prof == DIJUN_HDR_PROFILE_8_4 && is_identity_hlg_compat_curve(metadata)) {
        if (!bl->y || !bl->cb || !bl->cr || !out->y || !out->cb || !out->cr ||
            bl->width < 2u || bl->height < 2u || (bl->width & 1u) || (bl->height & 1u) ||
            out->width != bl->width || out->height != bl->height ||
            (bl->bit_depth != 8u && bl->bit_depth != 10u)) {
            return false;
        }
        const uint32_t w = bl->width;
        const uint32_t h = bl->height;
        const uint32_t cw = w >> 1;
        const double y_off  = (bl->bit_depth == 10u) ? 64.0 : 16.0;
        const double y_span = (bl->bit_depth == 10u) ? 876.0 : 219.0;
        const double c_mid  = (bl->bit_depth == 10u) ? 512.0 : 128.0;
        const double c_span = (bl->bit_depth == 10u) ? 896.0 : 224.0;

        for (uint32_t y = 0u; y < h; y++) {
            uint32_t cy = y >> 1;
            for (uint32_t x = 0u; x < w; x += 2u) {
                uint32_t cx = x >> 1;
                double cb_n = ((double)bl->cb[(size_t)cy * cw + cx] - c_mid) / c_span;
                double cr_n = ((double)bl->cr[(size_t)cy * cw + cx] - c_mid) / c_span;
                double pq_pair[2][3];
                for (uint32_t dx = 0u; dx < 2u; dx++) {
                    double y_n = clamp_f64(((double)bl->y[(size_t)y * w + x + dx] - y_off) / y_span, 0.0, 1.0);
                    double hlg_rgb[3] = {
                        clamp_f64(y_n + 1.4746 * cr_n, 0.0, 1.0),
                        clamp_f64(y_n - 0.16455312684366 * cb_n - 0.57135312684366 * cr_n, 0.0, 1.0),
                        clamp_f64(y_n + 1.8814 * cb_n, 0.0, 1.0)
                    };
                    (void)dijun_cb1_hlg_to_pq_rgb(hlg_rgb, 1000.0, pq_pair[dx]);
                }
                for (uint32_t dx = 0u; dx < 2u; dx++) {
                    double yl = 0.2627 * pq_pair[dx][0] + 0.6780 * pq_pair[dx][1] + 0.0593 * pq_pair[dx][2];
                    int32_t y12 = (int32_t)llround(256.0 + 3504.0 * yl);
                    out->y[(size_t)y * w + x + dx] = (uint16_t)clamp_i32(y12, 0, 4095);
                }
                double yl0 = 0.2627 * pq_pair[0][0] + 0.6780 * pq_pair[0][1] + 0.0593 * pq_pair[0][2];
                double yl1 = 0.2627 * pq_pair[1][0] + 0.6780 * pq_pair[1][1] + 0.0593 * pq_pair[1][2];
                double cbf = 2048.0 + 3584.0 * ((pq_pair[0][2] - yl0) + (pq_pair[1][2] - yl1)) / (2.0 * 1.8814);
                double crf = 2048.0 + 3584.0 * ((pq_pair[0][0] - yl0) + (pq_pair[1][0] - yl1)) / (2.0 * 1.4746);
                out->cb[(size_t)y * cw + cx] = (uint16_t)clamp_i32((int32_t)llround(cbf), 0, 4095);
                out->cr[(size_t)y * cw + cx] = (uint16_t)clamp_i32((int32_t)llround(crf), 0, 4095);
            }
        }
        out->bit_depth = 12u;
        out->is_profile5_ipt = false;
        out->is_profile84_hlg_converted = true;
        return true;
    }

    const dijun_hdr_frame_420_t *use_el = (prof == DIJUN_HDR_PROFILE_7_FEL) ? el : NULL;
    return dijun_cb1_reconstruct_fel_frame(metadata, metadata_bytes, bl, use_el, out);
}
