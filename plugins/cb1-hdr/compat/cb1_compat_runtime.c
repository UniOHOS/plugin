/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Minimal matched FFmpeg 9.0 + libplacebo 7.372.0 runtime shim for CB1 dvbridge_core on dijun ARM64.
 * Strictly zero abort(), zero assert(), zero fchmod(), zero emutls. */
#include <libavutil/dovi_meta.h>
#include <libavutil/mem.h>
#include <libavutil/crc.h>
#include <libavutil/bswap.h>
#include <libplacebo/colorspace.h>
#include <libplacebo/renderer.h>
#include <libplacebo/shaders/colorspace.h>
#include "dvbridge_placebo.h"
#include "dvbridge_metadata_bounds.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void *av_mallocz(size_t size)
{
    if (size == 0) {
        size = 1;
    }
    return calloc(1, size);
}

void av_free(void *ptr)
{
    free(ptr);
}

static size_t align_up(size_t v, size_t a)
{
    return (v + a - 1u) & ~(a - 1u);
}

AVDOVIMetadata *av_dovi_metadata_alloc(size_t *size)
{
    size_t hdr_off = align_up(sizeof(AVDOVIMetadata), _Alignof(AVDOVIRpuDataHeader));
    size_t map_off = align_up(hdr_off + sizeof(AVDOVIRpuDataHeader), _Alignof(AVDOVIDataMapping));
    size_t col_off = align_up(map_off + sizeof(AVDOVIDataMapping), _Alignof(AVDOVIColorMetadata));
    size_t ext_off = align_up(col_off + sizeof(AVDOVIColorMetadata), _Alignof(AVDOVIDmData));
    size_t ext_sz  = align_up(sizeof(AVDOVIDmData), _Alignof(AVDOVIDmData));
    size_t total   = ext_off + (size_t)AV_DOVI_MAX_EXT_BLOCKS * ext_sz;

    AVDOVIMetadata *m = (AVDOVIMetadata *)calloc(1, total);
    if (!m) {
        return NULL;
    }
    m->header_offset    = hdr_off;
    m->mapping_offset   = map_off;
    m->color_offset     = col_off;
    m->ext_block_offset = ext_off;
    m->ext_block_size   = ext_sz;
    m->num_ext_blocks   = 0;
    if (size) {
        *size = total;
    }
    return m;
}

AVDOVIDmData *av_dovi_find_level(const AVDOVIMetadata *data, uint8_t level)
{
    if (!data || data->num_ext_blocks <= 0 || data->num_ext_blocks > AV_DOVI_MAX_EXT_BLOCKS) {
        return NULL;
    }
    for (int i = 0; i < data->num_ext_blocks; i++) {
        AVDOVIDmData *ext = av_dovi_get_ext(data, i);
        if (ext->level == level) {
            return ext;
        }
    }
    return NULL;
}

/* Non-reflected MSB-first CRC-32/MPEG-2 (poly 0x04C11DB7), matching FFmpeg AV_CRC_32_IEEE
 * semantics where av_bswap32(av_crc(tbl, UINT32_MAX, buf, len)) yields big-endian CRC
 * and appending AV_WB32(buf+124, crc) makes av_bswap32(av_crc(tbl, UINT32_MAX, buf, 128)) == 0. */
static const AVCRC k_crc32_ieee_dummy = 0x04C11DB7u;

const AVCRC *av_crc_get_table(AVCRCId crc_id)
{
    if (crc_id == AV_CRC_32_IEEE) {
        return &k_crc32_ieee_dummy;
    }
    return NULL;
}

uint32_t av_crc(const AVCRC *ctx, uint32_t crc, const uint8_t *buffer, size_t length)
{
    if (!ctx || (!buffer && length > 0)) {
        return crc;
    }
    uint32_t poly = *ctx;
    uint32_t reg = av_bswap32(crc);
    for (size_t i = 0; i < length; i++) {
        reg ^= ((uint32_t)buffer[i] << 24);
        for (int bit = 0; bit < 8; bit++) {
            if (reg & 0x80000000u) {
                reg = (reg << 1) ^ poly;
            } else {
                reg <<= 1;
            }
        }
    }
    return av_bswap32(reg);
}

static const struct pl_raw_primaries k_prim_bt709 = {
    .red = {0.640f, 0.330f}, .green = {0.300f, 0.600f},
    .blue = {0.150f, 0.060f}, .white = {0.3127f, 0.3290f}
};
static const struct pl_raw_primaries k_prim_bt2020 = {
    .red = {0.708f, 0.292f}, .green = {0.170f, 0.797f},
    .blue = {0.131f, 0.046f}, .white = {0.3127f, 0.3290f}
};
static const struct pl_raw_primaries k_prim_display_p3 = {
    .red = {0.680f, 0.320f}, .green = {0.265f, 0.690f},
    .blue = {0.150f, 0.060f}, .white = {0.3127f, 0.3290f}
};
static const struct pl_raw_primaries k_prim_dci_p3 = {
    .red = {0.680f, 0.320f}, .green = {0.265f, 0.690f},
    .blue = {0.150f, 0.060f}, .white = {0.3140f, 0.3510f}
};
static const struct pl_raw_primaries k_prim_aces_ap0 = {
    .red = {0.7347f, 0.2653f}, .green = {0.0000f, 1.0000f},
    .blue = {0.0001f, -0.0770f}, .white = {0.32168f, 0.33767f}
};

const struct pl_raw_primaries *pl_raw_primaries_get(enum pl_color_primaries prim)
{
    switch (prim) {
    case PL_COLOR_PRIM_BT_709:     return &k_prim_bt709;
    case PL_COLOR_PRIM_BT_2020:    return &k_prim_bt2020;
    case PL_COLOR_PRIM_DISPLAY_P3: return &k_prim_display_p3;
    case PL_COLOR_PRIM_DCI_P3:     return &k_prim_dci_p3;
    case PL_COLOR_PRIM_ACES_AP0:   return &k_prim_aces_ap0;
    default:                       return &k_prim_bt2020;
    }
}

bool pl_primaries_valid(const struct pl_raw_primaries *prim)
{
    if (!prim) {
        return false;
    }
    const struct pl_cie_xy pts[4] = { prim->red, prim->green, prim->blue, prim->white };
    for (int i = 0; i < 4; i++) {
        if (!isfinite(pts[i].x) || !isfinite(pts[i].y) || pts[i].y <= 0.0f) {
            return false;
        }
    }
    return true;
}

float pl_hdr_rescale(enum pl_hdr_scaling from, enum pl_hdr_scaling to, float x)
{
    static const double m1 = 2610.0 / 16384.0;
    static const double m2 = 2523.0 / 32.0;
    static const double c1 = 3424.0 / 4096.0;
    static const double c2 = 2413.0 / 128.0;
    static const double c3 = 2392.0 / 128.0;
    if (from == to) {
        return x;
    }
    if (from == PL_HDR_NITS && to == PL_HDR_PQ) {
        double l = fmax(0.0, fmin(10000.0, (double)x)) / 10000.0;
        double p = pow(l, m1);
        return (float)pow((c1 + c2 * p) / (1.0 + c3 * p), m2);
    }
    if (from == PL_HDR_PQ && to == PL_HDR_NITS) {
        double q = fmax(0.0, fmin(1.0, (double)x));
        double p = pow(q, 1.0 / m2);
        double num = fmax(p - c1, 0.0);
        double den = fmax(c2 - c3 * p, 1e-12);
        return (float)(10000.0 * pow(num / den, 1.0 / m1));
    }
    return x;
}

unsigned pl_cb1_processing_abi(void)
{
    return PL_CB1_PROCESSING_ABI;
}

unsigned pl_cb1_dovi_reference_abi(void)
{
    return PL_CB1_DOVI_REFERENCE_ABI;
}

bool dvbridge_map_color(struct dvbridge_color *out, const void *metadata,
                        size_t bytes, bool enhancement_layer_paired)
{
    if (!out || !metadata || (uintptr_t)metadata % _Alignof(AVDOVIMetadata)) {
        return false;
    }
    const AVDOVIMetadata *m = (const AVDOVIMetadata *)metadata;
    if (!dvbridge_metadata_bounds(m, bytes)) {
        return false;
    }
    const AVDOVIRpuDataHeader *h = av_dovi_get_header(m);
    const AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    const AVDOVIColorMetadata *color = av_dovi_get_color(m);
    if ((h->disable_residual_flag != 0 && h->disable_residual_flag != 1) ||
        color->signal_eotf != 65535 ||
        (color->signal_color_space != 0 && color->signal_color_space != 2) ||
        color->signal_eotf_param0 || color->signal_eotf_param1 || color->signal_eotf_param2 ||
        color->source_min_pq > color->source_max_pq || color->source_max_pq > 4095) {
        return false;
    }
    if (h->bl_bit_depth < 8 || h->bl_bit_depth > 16 || h->coef_log2_denom > 30) {
        return false;
    }
    if (!h->disable_residual_flag &&
        (h->el_bit_depth < 8 || h->el_bit_depth > 16 ||
         map->nlq_method_idc != AV_DOVI_NLQ_LINEAR_DZ)) {
        return false;
    }
    for (int c = 0; c < 3; ++c) {
        const AVDOVIReshapingCurve *curve = &map->curves[c];
        if (curve->num_pivots < 2 || curve->num_pivots > 9) {
            return false;
        }
        if (!color->ycc_to_rgb_offset[c].den) {
            return false;
        }
        for (int p = 0; p < curve->num_pivots; ++p) {
            if (curve->pivots[p] >= (1u << h->bl_bit_depth) ||
                (p && curve->pivots[p] < curve->pivots[p - 1])) {
                return false;
            }
        }
        for (int p = 0; p + 1 < curve->num_pivots; ++p) {
            if (curve->mapping_idc[p] == AV_DOVI_MAPPING_POLYNOMIAL) {
                if (curve->poly_order[p] > 2) {
                    return false;
                }
            } else if (curve->mapping_idc[p] == AV_DOVI_MAPPING_MMR) {
                if (curve->mmr_order[p] < 1 || curve->mmr_order[p] > 3) {
                    return false;
                }
            } else {
                return false;
            }
        }
    }
    for (int i = 0; i < 9; ++i) {
        if (!color->ycc_to_rgb_matrix[i].den || !color->rgb_to_lms_matrix[i].den) {
            return false;
        }
    }

    struct dvbridge_color cand;
    memset(&cand, 0, sizeof(cand));
    cand.color.primaries = PL_COLOR_PRIM_BT_2020;
    cand.color.transfer  = PL_COLOR_TRC_PQ;
    cand.color.hdr.prim  = *pl_raw_primaries_get(PL_COLOR_PRIM_BT_2020);
    cand.color.hdr.min_luma = pl_hdr_rescale(PL_HDR_PQ, PL_HDR_NITS, color->source_min_pq / 4095.0f);
    cand.color.hdr.max_luma = pl_hdr_rescale(PL_HDR_PQ, PL_HDR_NITS, color->source_max_pq / 4095.0f);
    cand.repr.sys = PL_COLOR_SYSTEM_DOLBYVISION;
    cand.repr.levels = h->bl_video_full_range_flag ? PL_COLOR_LEVELS_FULL : PL_COLOR_LEVELS_LIMITED;
    cand.repr.bits.color_depth = h->bl_bit_depth;
    for (int i = 0; i < 3; i++) {
        cand.dovi.nonlinear_offset[i] = (float)av_q2d(color->ycc_to_rgb_offset[i]);
        for (int j = 0; j < 3; j++) {
            cand.dovi.nonlinear[i][j] = (float)av_q2d(color->ycc_to_rgb_matrix[3 * i + j]);
            cand.dovi.linear[i][j]    = (float)av_q2d(color->rgb_to_lms_matrix[3 * i + j]);
        }
    }
    bool residual = !h->disable_residual_flag && !dvbridge_dv_is_mel(m);
    for (int c = 0; c < 3; c++) {
        if (residual && map->nlq[c].vdr_in_max) {
            cand.dovi.nlq_active = true;
        }
    }
    if (cand.dovi.nlq_active && !enhancement_layer_paired) {
        return false;
    }
    *out = cand;
    out->repr.dovi = &out->dovi;
    return true;
}

/* Minimal libplacebo GPU stubs for offline / non-GL compilation of upstream cb1_master_* files */
pl_fmt pl_find_fmt(pl_gpu gpu, enum pl_fmt_type type, int num_comps,
                   int min_depth, int host_bits, enum pl_fmt_caps caps)
{
    (void)gpu; (void)type; (void)num_comps; (void)min_depth; (void)host_bits; (void)caps;
    return NULL;
}

pl_tex pl_tex_create(pl_gpu gpu, const struct pl_tex_params *params)
{
    (void)gpu; (void)params;
    return NULL;
}

void pl_tex_destroy(pl_gpu gpu, pl_tex *tex)
{
    (void)gpu;
    if (tex) {
        *tex = NULL;
    }
}

bool pl_cb1_dovi_reference_frame_supported(const struct pl_frame *frame, unsigned depth)
{
    (void)frame; (void)depth;
    return false;
}

bool pl_render_image(pl_renderer rr, const struct pl_frame *image,
                     const struct pl_frame *target, const struct pl_render_params *params)
{
    (void)rr; (void)image; (void)target; (void)params;
    return false;
}

bool pl_render_image_cb1_active_rows(pl_renderer rr, const struct pl_frame *image,
                                     const struct pl_frame *target,
                                     const struct pl_render_params *params,
                                     int y0, int y1)
{
    (void)rr; (void)image; (void)target; (void)params; (void)y0; (void)y1;
    return false;
}
