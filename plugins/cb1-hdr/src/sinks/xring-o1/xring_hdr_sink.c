/* SPDX-License-Identifier: GPL-2.0-or-later */
/* dijun XRING O1 Dual HDR Output Sink Backend:
 *   1. Internal OLED DSI-1 (DIJUN_SINK_OLED_HDR10_PEAK_3200):
 *      - Reconstructed 12-bit BL+EL+RPU -> CMv2.9/CMv4.0 tone mapping -> P010 + AB30 10-bit frames
 *      - Populates mi_disp DISP_FEATURE_PEAK_HDR_MODE(27) & DISP_FEATURE_DYN_HDR_STATUS(34) requests
 *      - Populates CTA-861.G HDR Static Metadata
 *   2. External Type-C DP-1 Alt-Mode (DIJUN_SINK_DP_TV_LED_TUNNEL / DIJUN_SINK_DP_LLDV):
 *      - Bit-exact 12-bit source-domain / LLDV 4:2:2 -> RGB8 tunnel packing with ETSI GS CCM 001
 *        clause 6.4 parity-scrambled 128-byte CRC32 metadata packet embedding
 *      - Populates xring_dpu_color.h dp_hdr_metadata / dp_hdr_static_metadata /
 *        dp_hdr_dynamic_metadata + CTA-861 dynamic HDR VSIF (OUI 0x00D046)
 * Strictly zero abort(), zero assert(), zero fchmod(), zero emutls, zero live device I/O.
 */
#include "uniohos_cb1_hdr.h"
#include "dvbridge_metadata_bounds.h"
#include <libavutil/crc.h>
#include <libavutil/bswap.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Compile-time UAPI layout verification against dijun kernel headers (mi_disp.h & xring_dpu_color.h) */
_Static_assert(sizeof(dijun_mi_disp_feature_req_t) == 48, "mi_disp disp_feature_req ABI mismatch");
_Static_assert(sizeof(dijun_dp_hdr_static_metadata_t) == 32, "xring dp_hdr_static_metadata ABI mismatch");
_Static_assert(sizeof(dijun_dp_hdr_dynamic_metadata_t) == 136, "xring dp_hdr_dynamic_metadata ABI mismatch");
_Static_assert(sizeof(dijun_dp_hdr_metadata_t) == 24, "xring dp_hdr_metadata ABI mismatch");

static inline double clamp01(double v)
{
    return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
}

static inline uint32_t clamp_u32(int32_t v, int32_t hi)
{
    if (v < 0) return 0u;
    if (v > hi) return (uint32_t)hi;
    return (uint32_t)v;
}

static double pq_code_to_nits(uint16_t pq12)
{
    static const double m1 = 2610.0 / 16384.0;
    static const double m2 = 2523.0 / 32.0;
    static const double c1 = 3424.0 / 4096.0;
    static const double c2 = 2413.0 / 128.0;
    static const double c3 = 2392.0 / 128.0;
    double q = clamp01((double)pq12 / 4095.0);
    double p = pow(q, 1.0 / m2);
    double num = fmax(p - c1, 0.0);
    double den = fmax(c2 - c3 * p, 1e-15);
    return 10000.0 * pow(num / den, 1.0 / m1);
}

static void fill_bt2020_static_metadata(dijun_dp_hdr_static_metadata_t *sm,
                                        uint16_t max_lum_nits,
                                        uint16_t min_lum_0001_nits,
                                        uint16_t max_cll,
                                        uint16_t max_fall)
{
    memset(sm, 0, sizeof(*sm));
    sm->eotf = DIJUN_DP_EOTF_PQ;
    sm->static_metadata_type = DIJUN_DP_STATIC_METADATA_TYPE_1;
    /* BT.2020 CTA-861.G coordinates in 0.00002 units:
     * R=(0.708,0.292) G=(0.170,0.797) B=(0.131,0.046) W=(0.3127,0.3290) */
    sm->display_primaries_red_x   = 35400u;
    sm->display_primaries_red_y   = 14600u;
    sm->display_primaries_green_x =  8500u;
    sm->display_primaries_green_y = 39850u;
    sm->display_primaries_blue_x  =  6550u;
    sm->display_primaries_blue_y  =  2300u;
    sm->white_point_x             = 15635u;
    sm->white_point_y             = 16450u;
    sm->max_display_luminance     = max_lum_nits;
    sm->min_display_luminance     = min_lum_0001_nits;
    sm->max_cll                   = max_cll;
    sm->max_fall                  = max_fall;
}

static void fill_rpu_vsif(uint8_t vsif[31], uint32_t *vsif_len, bool low_latency,
                            bool has_l11, const AVDOVIDmLevel11 *l11)
{
    memset(vsif, 0, 31u);
    /* CTA-861 Vendor-Specific InfoFrame header (4B: type=0x81, ver=0x01, len=27, cksum) + 27B payload */
    vsif[0] = 0x81u; /* CTA-861 VSIF Type */
    vsif[1] = 0x01u; /* Version 1 */
    vsif[2] = 0x1Bu; /* Payload length = 27 bytes */
    /* IEEE Registration Identifier 0x00D046 (LSB first) */
    vsif[4] = DIJUN_RPU_VSIF_OUI_0;
    vsif[5] = DIJUN_RPU_VSIF_OUI_1;
    vsif[6] = DIJUN_RPU_VSIF_OUI_2;
    /* PB4: bit0=Dynamic_HDR_Signal(1), bit1=Low_Latency(0=TV-Led, 1=LLDV) */
    vsif[7] = (uint8_t)(0x01u | (low_latency ? 0x02u : 0x00u));
    /* PB5: Backlight_Ctrl_MD_Present=0, Aux_MD_Present=0, L11_MD_Present */
    vsif[8] = has_l11 ? 0x20u : 0x00u;
    if (has_l11 && l11) {
        vsif[9]  = (uint8_t)((l11->content_type & 0x0Fu) | ((l11->whitepoint & 0x0Fu) << 4));
        vsif[10] = (uint8_t)(l11->reference_mode_flag ? 0x01u : 0x00u);
    }
    /* CTA-861 checksum: sum of all bytes mod 256 == 0 */
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 31u; i++) {
        if (i != 3u) sum += vsif[i];
    }
    vsif[3] = (uint8_t)((256u - (sum & 0xFFu)) & 0xFFu);
    if (vsif_len) {
        *vsif_len = 31u;
    }
}

/* Convert reconstructed 12-bit opponent sample (Y, Cb, Cr) to normalized PQ RGB [0, 1] */
static void source_code_to_pq_rgb(const AVDOVIColorMetadata *c, bool is_ipt,
                                  double norm_scale, uint16_t y_code,
                                  uint16_t cb_code, uint16_t cr_code,
                                  double pq_rgb[3])
{
    double in[3] = {
        (double)y_code / norm_scale,
        (double)cb_code / norm_scale,
        (double)cr_code / norm_scale
    };
    double mat[9], off[3];
    for (int i = 0; i < 9; i++) {
        mat[i] = av_q2d(c->ycc_to_rgb_matrix[i]);
    }
    for (int i = 0; i < 3; i++) {
        off[i] = av_q2d(c->ycc_to_rgb_offset[i]);
    }

    double tmp[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            tmp[i] += mat[3 * i + j] * (in[j] - off[j]);
        }
    }

    if (!is_ipt) {
        for (int i = 0; i < 3; i++) {
            pq_rgb[i] = clamp01(tmp[i]);
        }
        return;
    }

    /* Profile 5 IPT-PQ-C2: tmp holds LMS_PQ; linearize, apply rgb_to_lms_matrix (actually LMS->RGB), re-encode PQ */
    static const double m1 = 2610.0 / 16384.0;
    static const double m2 = 2523.0 / 32.0;
    static const double c1 = 3424.0 / 4096.0;
    static const double c2 = 2413.0 / 128.0;
    static const double c3 = 2392.0 / 128.0;
    double lms_lin[3];
    for (int i = 0; i < 3; i++) {
        double q = clamp01(tmp[i]);
        double p = pow(q, 1.0 / m2);
        double num = fmax(p - c1, 0.0);
        double den = fmax(c2 - c3 * p, 1e-15);
        lms_lin[i] = pow(num / den, 1.0 / m1);
    }
    for (int i = 0; i < 3; i++) {
        double lin = 0.0;
        for (int j = 0; j < 3; j++) {
            lin += av_q2d(c->rgb_to_lms_matrix[3 * i + j]) * lms_lin[j];
        }
        double p = pow(clamp01(lin), m1);
        pq_rgb[i] = clamp01(pow((c1 + c2 * p) / (1.0 + c3 * p), m2));
    }
}

/* ---- Sink 1: Internal OLED Peak HDR 3200 nits (P010 + AB30 + mi_disp control) ---- */

bool dijun_xring_sink_render_oled_peak_hdr(const AVDOVIMetadata *metadata,
                                           size_t metadata_bytes,
                                           const dijun_hdr_reconstructed_422_t *recon,
                                           const dijun_hdr_tonemap_cfg_t *cfg,
                                           dijun_oled_hdr_output_t *out)
{
    if (!metadata || !recon || !cfg || !out ||
        !recon->y || !recon->cb || !recon->cr ||
        !out->p010_y || !out->p010_uv ||
        !dvbridge_metadata_bounds(metadata, metadata_bytes) ||
        recon->width < 2 || recon->height < 2 ||
        (recon->width & 1u) || (recon->height & 1u) ||
        (recon->bit_depth != 10 && recon->bit_depth != 12)) {
        return false;
    }

    const uint32_t w  = recon->width;
    const uint32_t h  = recon->height;
    const uint32_t cw = w >> 1;
    const uint32_t ch = h >> 1;
    const double norm = (double)((1u << recon->bit_depth) - 1u);
    const AVDOVIColorMetadata *color = av_dovi_get_color(metadata);

    uint16_t *y10  = (uint16_t *)calloc((size_t)w * h, sizeof(uint16_t));
    uint16_t *cb10 = (uint16_t *)calloc((size_t)cw * ch, sizeof(uint16_t));
    uint16_t *cr10 = (uint16_t *)calloc((size_t)cw * ch, sizeof(uint16_t));
    double   *cb_accum = (double *)calloc((size_t)cw * ch, sizeof(double));
    double   *cr_accum = (double *)calloc((size_t)cw * ch, sizeof(double));
    if (!y10 || !cb10 || !cr10 || !cb_accum || !cr_accum) {
        free(y10); free(cb10); free(cr10); free(cb_accum); free(cr_accum);
        return false;
    }

    bool any_cmv4 = false;
    for (uint32_t y = 0; y < h; y++) {
        uint32_t cy = y >> 1;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t cx = x >> 1;
            double pq_in[3], pq_out[3];
            source_code_to_pq_rgb(color, recon->is_profile5_ipt, norm,
                                  recon->y[(size_t)y * w + x],
                                  recon->cb[(size_t)y * cw + cx],
                                  recon->cr[(size_t)y * cw + cx],
                                  pq_in);
            bool used_cm4 = false;
            if (!dijun_cb1_cmv4_tonemap_rgb(metadata, metadata_bytes, cfg, pq_in, pq_out, &used_cm4)) {
                free(y10); free(cb10); free(cr10); free(cb_accum); free(cr_accum);
                return false;
            }
            any_cmv4 |= used_cm4;

            /* Optional ABGR2101010 (AB30): A2[31:30]=3 | B10[29:20] | G10[19:10] | R10[9:0] */
            if (out->ab30_pixels) {
                uint32_t r10 = clamp_u32((int32_t)llround(pq_out[0] * 1023.0), 1023);
                uint32_t g10 = clamp_u32((int32_t)llround(pq_out[1] * 1023.0), 1023);
                uint32_t b10 = clamp_u32((int32_t)llround(pq_out[2] * 1023.0), 1023);
                out->ab30_pixels[(size_t)y * w + x] =
                    0xC0000000u | (b10 << 20) | (g10 << 10) | r10;
            }

            /* BT.2020 NCL PQ RGB -> 10-bit limited-range YCbCr (P010: Y in 64..940, Cb/Cr in 64..960) */
            double y_f  = 0.2627 * pq_out[0] + 0.6780 * pq_out[1] + 0.0593 * pq_out[2];
            double cb_f = (pq_out[2] - y_f) / 1.8814;
            double cr_f = (pq_out[0] - y_f) / 1.4746;
            y10[(size_t)y * w + x] = (uint16_t)clamp_u32((int32_t)llround(64.0 + 876.0 * y_f), 1023);
            cb_accum[(size_t)cy * cw + cx] += cb_f;
            cr_accum[(size_t)cy * cw + cx] += cr_f;
        }
    }

    for (size_t i = 0; i < (size_t)cw * ch; i++) {
        double cb_avg = cb_accum[i] * 0.25;
        double cr_avg = cr_accum[i] * 0.25;
        cb10[i] = (uint16_t)clamp_u32((int32_t)llround(512.0 + 896.0 * cb_avg), 1023);
        cr10[i] = (uint16_t)clamp_u32((int32_t)llround(512.0 + 896.0 * cr_avg), 1023);
    }

    bool packed = dijun_cb1_pack_p010(y10, cb10, cr10, w, h, out->p010_y, out->p010_uv);
    free(y10); free(cb10); free(cr10); free(cb_accum); free(cr_accum);
    if (!packed) {
        return false;
    }

    out->width             = w;
    out->height            = h;
    out->p010_fourcc       = DIJUN_DRM_FORMAT_P010;
    out->p010_stride_bytes = w * 2u;
    out->ab30_fourcc       = DIJUN_DRM_FORMAT_ABGR2101010;
    out->cmv40_active      = any_cmv4;
    out->effective_peak_nits = cfg->target_peak_nits;

    const AVDOVIDmData *l1 = av_dovi_find_level(metadata, 1);
    const AVDOVIDmData *l6 = av_dovi_find_level(metadata, 6);
    out->effective_scene_max_nits = l1 ? pq_code_to_nits(l1->l1.max_pq) : pq_code_to_nits(color->source_max_pq);
    out->effective_scene_avg_nits = l1 ? pq_code_to_nits(l1->l1.avg_pq) : out->effective_scene_max_nits * 0.35;

    /* Populate mi_disp DISP_FEATURE_PEAK_HDR_MODE=27 & DISP_FEATURE_DYN_HDR_STATUS=34 control requests */
    memset(&out->peak_hdr_req, 0, sizeof(out->peak_hdr_req));
    out->peak_hdr_req.base.flag    = DIJUN_MI_DISP_FLAG_BLOCK;
    out->peak_hdr_req.base.disp_id = DIJUN_MI_DISP_PRIMARY;
    out->peak_hdr_req.feature_id   = DIJUN_DISP_FEATURE_PEAK_HDR_MODE;
    out->peak_hdr_req.feature_val  = (cfg->target_peak_nits >= 1000.0) ? 1 : 0;

    memset(&out->dyn_hdr_status_req, 0, sizeof(out->dyn_hdr_status_req));
    out->dyn_hdr_status_req.base.flag    = DIJUN_MI_DISP_FLAG_BLOCK;
    out->dyn_hdr_status_req.base.disp_id = DIJUN_MI_DISP_PRIMARY;
    out->dyn_hdr_status_req.feature_id   = DIJUN_DISP_FEATURE_DYN_HDR_STATUS;
    out->dyn_hdr_status_req.feature_val  = 1;

    uint16_t max_lum  = (uint16_t)clamp_u32((int32_t)llround(cfg->target_peak_nits), 10000);
    uint16_t min_lum  = (uint16_t)clamp_u32((int32_t)llround(cfg->target_black_nits * 10000.0), 65535);
    uint16_t max_cll  = (l6 && l6->l6.max_cll)  ? l6->l6.max_cll  : (uint16_t)clamp_u32((int32_t)llround(out->effective_scene_max_nits), 10000);
    uint16_t max_fall = (l6 && l6->l6.max_fall) ? l6->l6.max_fall : (uint16_t)clamp_u32((int32_t)llround(out->effective_scene_avg_nits), 10000);
    fill_bt2020_static_metadata(&out->cta861_static_hdr, max_lum, min_lum, max_cll, max_fall);
    return true;
}

/* ---- Sink 2: External DP-1 Alt-Mode (DP_TV_LED_TUNNEL / DP_LLDV) ---- */

/* ETSI GS CCM 001 V1.1.1 clause 6.4 exact parity-scrambled metadata bit embedding */
static inline uint32_t etsi_embed_chroma_lsb(uint32_t luma12, uint32_t chroma12,
                                             uint32_t raster, const uint32_t *packets,
                                             uint32_t packet_count)
{
    uint32_t packet = raster / 3072u;
    if (!packets || packet >= packet_count) {
        return chroma12;
    }
    uint32_t bit = raster % 1024u;
    uint32_t address = packet * 128u + (bit >> 3);
    uint32_t data_bit = (packets[address] >> (7u - (bit & 7u))) & 1u;
    uint32_t parity = (chroma12 >> 1u) ^ luma12;
    parity ^= parity >> 8u;
    parity ^= parity >> 4u;
    parity = (0x6996u >> (parity & 15u)) & 1u;
    return (chroma12 & 0xFFEu) | (data_bit ^ parity);
}

bool dijun_xring_sink_render_dp_tunnel(struct dvbridge_context *ctx,
                                       const AVDOVIMetadata *metadata,
                                       size_t metadata_bytes,
                                       double pts,
                                       const dijun_hdr_reconstructed_422_t *recon,
                                       dijun_sink_mode_t mode,
                                       const dijun_hdr_tonemap_cfg_t *lldv_cfg,
                                       bool fel_reconstructed,
                                       dijun_dp_tunnel_output_t *out)
{
    if (!ctx || !metadata || !recon || !out ||
        !recon->y || !recon->cb || !recon->cr || !out->rgb8_pixels ||
        (mode != DIJUN_SINK_DP_TV_LED_TUNNEL && mode != DIJUN_SINK_DP_LLDV) ||
        recon->width < 2 || recon->height < 2 ||
        (recon->width & 1u) || (recon->height & 1u) ||
        recon->bit_depth != 12) {
        return false;
    }

    const uint32_t w  = recon->width;
    const uint32_t h  = recon->height;
    const uint32_t cw = w >> 1;

    struct dvbridge_geometry geom;
    memset(&geom, 0, sizeof(geom));
    geom.source_width  = (int)w;
    geom.source_height = (int)h;
    geom.x             = 0;
    geom.y             = 0;
    geom.width         = (int)w;
    geom.height        = (int)h;
    geom.target_width  = (int)w;
    geom.target_height = (int)h;

    const uint32_t *packets = NULL;
    unsigned packet_count = 0;
    struct dvbridge_candidate *cand = NULL;

    if (mode == DIJUN_SINK_DP_TV_LED_TUNNEL) {
        /* Try Master Source Output (preserving native/Profile 5 IPT matrices), fallback to canonical output */
        cand = dvbridge_prepare_master_source_output(ctx, metadata, metadata_bytes, pts, geom, fel_reconstructed, false);
        if (!cand) {
            cand = dvbridge_prepare_output(ctx, metadata, metadata_bytes, pts, geom, fel_reconstructed, false);
        }
        if (!cand) {
            return false;
        }
        packets = dvbridge_packets(cand, &packet_count);
        if (!packets || packet_count == 0 || packet_count > 5u) {
            dvbridge_candidate_destroy(cand);
            return false;
        }
        if (!dvbridge_commit(ctx, cand)) {
            dvbridge_candidate_destroy(cand);
            return false;
        }
    }

    const AVDOVIColorMetadata *color = av_dovi_get_color(metadata);
    const double norm12 = 4095.0;

    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x += 2u) {
            uint32_t cx = x >> 1;
            uint32_t y0, y1, cb, cr;

            if (mode == DIJUN_SINK_DP_TV_LED_TUNNEL) {
                /* Bit-exact 12-bit source-domain codes (YCbCr or Profile 5 IPT-PQ-C2) */
                y0 = recon->y[(size_t)y * w + x] & 0xFFFu;
                y1 = recon->y[(size_t)y * w + x + 1u] & 0xFFFu;
                cb = recon->cb[(size_t)y * cw + cx] & 0xFFFu;
                cr = recon->cr[(size_t)y * cw + cx] & 0xFFFu;
            } else {
                /* Player-Led LLDV: apply CMv2.9/CMv4.0 tone map and pack 12-bit BT.2020 YCbCr 4:2:2 */
                dijun_hdr_tonemap_cfg_t def_cfg = {
                    .target_peak_nits = 1000.0,
                    .target_black_nits = 0.0,
                    .target_gamut = DVBRIDGE_GAMUT_BT2020,
                    .enable_cmv29_l2 = true,
                    .enable_cmv40_l3_l8 = true
                };
                const dijun_hdr_tonemap_cfg_t *use_cfg = lldv_cfg ? lldv_cfg : &def_cfg;
                double rgb0_in[3], rgb1_in[3], rgb0_out[3], rgb1_out[3];
                source_code_to_pq_rgb(color, recon->is_profile5_ipt, norm12,
                                      recon->y[(size_t)y * w + x],
                                      recon->cb[(size_t)y * cw + cx],
                                      recon->cr[(size_t)y * cw + cx], rgb0_in);
                source_code_to_pq_rgb(color, recon->is_profile5_ipt, norm12,
                                      recon->y[(size_t)y * w + x + 1u],
                                      recon->cb[(size_t)y * cw + cx],
                                      recon->cr[(size_t)y * cw + cx], rgb1_in);
                if (!dijun_cb1_cmv4_tonemap_rgb(metadata, metadata_bytes, use_cfg, rgb0_in, rgb0_out, NULL) ||
                    !dijun_cb1_cmv4_tonemap_rgb(metadata, metadata_bytes, use_cfg, rgb1_in, rgb1_out, NULL)) {
                    dvbridge_candidate_destroy(cand);
                    return false;
                }
                double l0 = 0.2627 * rgb0_out[0] + 0.6780 * rgb0_out[1] + 0.0593 * rgb0_out[2];
                double l1 = 0.2627 * rgb1_out[0] + 0.6780 * rgb1_out[1] + 0.0593 * rgb1_out[2];
                y0 = clamp_u32((int32_t)floor(256.0 + 3504.0 * l0 + 0.5), 4095);
                y1 = clamp_u32((int32_t)floor(256.0 + 3504.0 * l1 + 0.5), 4095);
                double cb_f = 2048.0 + 3584.0 * ((rgb0_out[2] - l0) + (rgb1_out[2] - l1)) / (2.0 * 1.8814);
                double cr_f = 2048.0 + 3584.0 * ((rgb0_out[0] - l0) + (rgb1_out[0] - l1)) / (2.0 * 1.4746);
                cb = clamp_u32((int32_t)floor(cb_f + 0.5), 4095);
                cr = clamp_u32((int32_t)floor(cr_f + 0.5), 4095);
            }

            uint32_t r0 = y * w + x;
            uint32_t r1 = r0 + 1u;
            uint32_t c0 = (mode == DIJUN_SINK_DP_TV_LED_TUNNEL)
                              ? etsi_embed_chroma_lsb(y0, cb, r0, packets, packet_count)
                              : cb;
            uint32_t c1 = (mode == DIJUN_SINK_DP_TV_LED_TUNNEL)
                              ? etsi_embed_chroma_lsb(y1, cr, r1, packets, packet_count)
                              : cr;

            /* ETSI GS CCM 001 clause 6.4 RGB8 byte container:
             * R = C >> 4, G = Y >> 4, B = ((C & 0xF) << 4) | (Y & 0xF) */
            uint32_t r_b0 = (c0 >> 4u) & 0xFFu;
            uint32_t g_b0 = (y0 >> 4u) & 0xFFu;
            uint32_t b_b0 = ((c0 & 0xFu) << 4u) | (y0 & 0xFu);
            out->rgb8_pixels[r0] = 0xFF000000u | (r_b0 << 16u) | (g_b0 << 8u) | b_b0;

            uint32_t r_b1 = (c1 >> 4u) & 0xFFu;
            uint32_t g_b1 = (y1 >> 4u) & 0xFFu;
            uint32_t b_b1 = ((c1 & 0xFu) << 4u) | (y1 & 0xFu);
            out->rgb8_pixels[r1] = 0xFF000000u | (r_b1 << 16u) | (g_b1 << 8u) | b_b1;
        }
    }

    out->width        = w;
    out->height       = h;
    out->mode         = mode;
    out->fourcc       = DIJUN_DRM_FORMAT_XRGB8888;
    out->stride_bytes = w * 4u;
    out->packet_count = packet_count;

    /* Populate CTA-861 dynamic HDR VSIF (OUI 0x00D046) */
    const AVDOVIDmData *l11_blk = av_dovi_find_level(metadata, 11);
    fill_rpu_vsif(out->vsif_payload, &out->vsif_len,
                    (mode == DIJUN_SINK_DP_LLDV),
                    (l11_blk != NULL),
                    l11_blk ? &l11_blk->l11 : NULL);

    /* Populate xring_dpu_color.h dp_hdr_static_metadata */
    const AVDOVIDmData *l6 = av_dovi_find_level(metadata, 6);
    uint16_t peak_nits = (mode == DIJUN_SINK_DP_LLDV && lldv_cfg)
                             ? (uint16_t)clamp_u32((int32_t)llround(lldv_cfg->target_peak_nits), 10000)
                             : (l6 && l6->l6.max_luminance ? l6->l6.max_luminance : (uint16_t)clamp_u32((int32_t)llround(pq_code_to_nits(color->source_max_pq)), 10000));
    uint16_t min_nits = (mode == DIJUN_SINK_DP_LLDV && lldv_cfg)
                            ? (uint16_t)clamp_u32((int32_t)llround(lldv_cfg->target_black_nits * 10000.0), 65535)
                            : (l6 ? l6->l6.min_luminance : 0u);
    fill_bt2020_static_metadata(&out->static_meta, peak_nits, min_nits,
                                l6 ? l6->l6.max_cll : 0u,
                                l6 ? l6->l6.max_fall : 0u);

    /* Populate xring_dpu_color.h dp_hdr_dynamic_metadata matching dp_panel.c:608 (data[0]=0x01 dynamic HDR) */
    memset(&out->dynamic_meta, 0, sizeof(out->dynamic_meta));
    out->dynamic_meta.data[0] = 0x01u; /* DYNAMIC_METADATA_TYPE_RPU low byte */
    out->dynamic_meta.data[1] = 0x00u; /* DYNAMIC_METADATA_TYPE_RPU high byte */
    out->dynamic_meta.data[2] = (uint8_t)out->vsif_len;
    out->dynamic_meta.data[3] = 0x00u;
    memcpy(&out->dynamic_meta.data[4], out->vsif_payload, out->vsif_len);
    out->dynamic_meta.size = 4u + out->vsif_len;

    /* Populate top-level dp_hdr_metadata descriptor */
    memset(&out->drm_hdr_meta, 0, sizeof(out->drm_hdr_meta));
    out->drm_hdr_meta.colorimetry = DIJUN_DP_COLORIMETRY_BT2020;
    if (mode == DIJUN_SINK_DP_LLDV) {
        out->drm_hdr_meta.type   = DIJUN_DP_META_TYPE_STATIC;
        out->drm_hdr_meta.buffer = &out->static_meta;
        out->drm_hdr_meta.size   = (uint32_t)sizeof(out->static_meta);
    } else {
        out->drm_hdr_meta.type   = DIJUN_DP_META_TYPE_DYNAMIC_RPU;
        out->drm_hdr_meta.buffer = &out->dynamic_meta;
        out->drm_hdr_meta.size   = out->dynamic_meta.size;
    }

    dvbridge_candidate_destroy(cand);
    return true;
}

/* Bit-exact extractor & CRC32 verifier for RGB8 tunnel frames */
bool dijun_xring_sink_verify_rgb8_tunnel_packets(const uint32_t *rgb8_pixels,
                                                 uint32_t width,
                                                 uint32_t height,
                                                 uint32_t expected_packet_count,
                                                 const uint32_t *expected_packets,
                                                 uint32_t *verified_crc_ok_count)
{
    if (verified_crc_ok_count) {
        *verified_crc_ok_count = 0u;
    }
    if (!rgb8_pixels || width < 2 || height < 2 ||
        expected_packet_count == 0 || expected_packet_count > 5u) {
        return false;
    }
    const uint64_t total_pixels = (uint64_t)width * (uint64_t)height;
    if (total_pixels < (uint64_t)expected_packet_count * 3072u) {
        return false;
    }

    const AVCRC *crc_tbl = av_crc_get_table(AV_CRC_32_IEEE);
    if (!crc_tbl) {
        return false;
    }

    uint32_t ok_pkts = 0;
    for (uint32_t pkt = 0; pkt < expected_packet_count; pkt++) {
        uint8_t recovered[3][128];
        memset(recovered, 0, sizeof(recovered));
        for (uint32_t rep = 0; rep < 3u; rep++) {
            for (uint32_t bit = 0; bit < 1024u; bit++) {
                uint32_t raster = pkt * 3072u + rep * 1024u + bit;
                uint32_t px = rgb8_pixels[raster];
                uint32_t r_b = (px >> 16u) & 0xFFu;
                uint32_t g_b = (px >>  8u) & 0xFFu;
                uint32_t b_b =  px         & 0xFFu;
                uint32_t c_code = (r_b << 4u) | ((b_b >> 4u) & 0xFu);
                uint32_t y_code = (g_b << 4u) | (b_b & 0xFu);
                uint32_t parity = (c_code >> 1u) ^ y_code;
                parity ^= parity >> 8u;
                parity ^= parity >> 4u;
                parity = (0x6996u >> (parity & 15u)) & 1u;
                uint32_t data_bit = (c_code & 1u) ^ parity;
                recovered[rep][bit >> 3] |= (uint8_t)(data_bit << (7u - (bit & 7u)));
            }
        }
        /* All 3 repetitions must match bit-for-bit */
        if (memcmp(recovered[0], recovered[1], 128u) != 0 ||
            memcmp(recovered[0], recovered[2], 128u) != 0) {
            return false;
        }
        /* IEEE CRC32 over full 128-byte packet must equal 0 */
        uint32_t rem = av_bswap32(av_crc(crc_tbl, UINT32_MAX, recovered[0], 128u));
        if (rem != 0u) {
            return false;
        }
        if (expected_packets) {
            for (uint32_t b = 0; b < 128u; b++) {
                if (recovered[0][b] != (uint8_t)expected_packets[pkt * 128u + b]) {
                    return false;
                }
            }
        }
        ok_pkts++;
    }

    if (verified_crc_ok_count) {
        *verified_crc_ok_count = ok_pkts;
    }
    return ok_pkts == expected_packet_count;
}
