/* SPDX-License-Identifier: GPL-2.0-or-later */
/* dijun ARM64 CB1 Dual-Layer dynamic HDR (ETSI GS CCM 001) FEL Player & Hardware Sink CLI Verifier
 * 100% pure offline / in-memory self-check CLI for AArch64 device & host verification.
 * Strictly zero abort(), zero assert(), zero fchmod(), zero emutls.
 */
#include "uniohos_cb1_hdr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void init_synthetic_p7_fel_rpu(AVDOVIMetadata *m)
{
    AVDOVIRpuDataHeader *h = av_dovi_get_header(m);
    AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    AVDOVIColorMetadata *c = av_dovi_get_color(m);

    h->rpu_type = 2;
    h->rpu_format = 18;
    h->vdr_rpu_profile = 1; /* Profile 7 */
    h->coef_log2_denom = 23;
    h->bl_video_full_range_flag = 0;
    h->bl_bit_depth = 10;
    h->el_bit_depth = 10;
    h->vdr_bit_depth = 12;
    h->spatial_resampling_filter_flag = 0;
    h->el_spatial_resampling_filter_flag = 1; /* 1080p half-res EL -> 4K BL */
    h->disable_residual_flag = 0;

    map->nlq_method_idc = AV_DOVI_NLQ_LINEAR_DZ;
    map->num_x_partitions = 1;
    map->num_y_partitions = 1;
    for (int ch = 0; ch < 3; ch++) {
        map->curves[ch].num_pivots = 2;
        map->curves[ch].pivots[0] = 0;
        map->curves[ch].pivots[1] = 1023;
        map->curves[ch].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
        map->curves[ch].poly_order[0] = 1;
        map->curves[ch].poly_coef[0][0] = 0;
        map->curves[ch].poly_coef[0][1] = INT64_C(1) << 23;
        map->nlq[ch].nlq_offset = 512;
        map->nlq[ch].vdr_in_max = 1048576;
        map->nlq[ch].linear_deadzone_slope = 8192;
        map->nlq[ch].linear_deadzone_threshold = 4096;
    }

    /* Canonical BT.2020 YCC->RGB & RGB->LMS matrices */
    static const int16_t ycc[9] = {9574, 0, 13802, 9574, -1540, -5348, 9574, 17610, 0};
    static const uint16_t lms[9] = {7222, 8771, 390, 2654, 12430, 1300, 0, 422, 15962};
    for (int i = 0; i < 9; i++) {
        c->ycc_to_rgb_matrix[i] = (AVRational){ycc[i], 8192};
        c->rgb_to_lms_matrix[i] = (AVRational){lms[i], 16384};
    }
    c->ycc_to_rgb_offset[0] = (AVRational){1, 16};
    c->ycc_to_rgb_offset[1] = (AVRational){1, 2};
    c->ycc_to_rgb_offset[2] = (AVRational){1, 2};
    c->signal_eotf = 65535;
    c->signal_bit_depth = 12;
    c->signal_color_space = 0;
    c->signal_chroma_format = 0;
    c->signal_full_range_flag = 1;
    c->source_min_pq = 7;
    c->source_max_pq = 3696; /* 4000 nits */
    c->source_diagonal = 42;

    /* L1 + L2 + L6 + CMv4.0 L3 + L254 */
    m->num_ext_blocks = 0;
    AVDOVIDmData *l1 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l1->level = 1;
    l1->l1.min_pq = 7;
    l1->l1.avg_pq = 1900;
    l1->l1.max_pq = 3500;

    AVDOVIDmData *l2 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l2->level = 2;
    l2->l2.target_max_pq = 3079; /* 1000 nits */
    l2->l2.trim_slope = 2048;
    l2->l2.trim_offset = 2048;
    l2->l2.trim_power = 2048;
    l2->l2.trim_chroma_weight = 2048;
    l2->l2.trim_saturation_gain = 2048;
    l2->l2.ms_weight = -1;

    AVDOVIDmData *l6 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l6->level = 6;
    l6->l6.max_luminance = 4000;
    l6->l6.min_luminance = 50;
    l6->l6.max_cll = 2800;
    l6->l6.max_fall = 400;
}

static int run_self_test(uint32_t width, uint32_t height)
{
    if (width < 64u) width = 64u;
    if (height < 64u) height = 64u;
    width &= ~3u;
    height &= ~3u;

    size_t meta_bytes = 0;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&meta_bytes);
    if (!m) {
        fprintf(stderr, "ERROR: av_dovi_metadata_alloc failed\n");
        return 1;
    }
    init_synthetic_p7_fel_rpu(m);

    /* Test CMv4.0 append decision */
    struct cb1_cmv40_options cm4_opt = {
        .mode = CB1_CMV40_ALWAYS, .trigger = 0, .headroom = 20, .tv_peak = 3200.0
    };
    AVDOVIMetadata *m_cm4 = NULL;
    size_t m_cm4_bytes = 0;
    enum cb1_cmv40_status cm4_st = CB1_CMV40_INVALID;
    if (!cb1_cmv40_output(&cm4_opt, m, meta_bytes, false, &m_cm4, &m_cm4_bytes, &cm4_st) ||
        cm4_st != CB1_CMV40_APPEND || !m_cm4) {
        fprintf(stderr, "ERROR: cb1_cmv40_output failed status=%d\n", (int)cm4_st);
        av_free(m);
        return 2;
    }

    const uint32_t cw = width >> 1;
    const uint32_t ch = height >> 1;
    const uint32_t ew = width >> 1;
    const uint32_t eh = height >> 1;
    const uint32_t ecw = ew >> 1;
    const uint32_t ech = eh >> 1;

    uint16_t *bl_y  = (uint16_t *)calloc((size_t)width * height, sizeof(uint16_t));
    uint16_t *bl_cb = (uint16_t *)calloc((size_t)cw * ch, sizeof(uint16_t));
    uint16_t *bl_cr = (uint16_t *)calloc((size_t)cw * ch, sizeof(uint16_t));
    uint16_t *el_y  = (uint16_t *)calloc((size_t)ew * eh, sizeof(uint16_t));
    uint16_t *el_cb = (uint16_t *)calloc((size_t)ecw * ech, sizeof(uint16_t));
    uint16_t *el_cr = (uint16_t *)calloc((size_t)ecw * ech, sizeof(uint16_t));
    uint16_t *rec_y  = (uint16_t *)calloc((size_t)width * height, sizeof(uint16_t));
    uint16_t *rec_cb = (uint16_t *)calloc((size_t)cw * height, sizeof(uint16_t));
    uint16_t *rec_cr = (uint16_t *)calloc((size_t)cw * height, sizeof(uint16_t));
    uint16_t *p010_y  = (uint16_t *)calloc((size_t)width * height, sizeof(uint16_t));
    uint16_t *p010_uv = (uint16_t *)calloc((size_t)width * ch, sizeof(uint16_t));
    uint32_t *ab30    = (uint32_t *)calloc((size_t)width * height, sizeof(uint32_t));
    uint32_t *rgb8    = (uint32_t *)calloc((size_t)width * height, sizeof(uint32_t));

    if (!bl_y || !bl_cb || !bl_cr || !el_y || !el_cb || !el_cr ||
        !rec_y || !rec_cb || !rec_cr || !p010_y || !p010_uv || !ab30 || !rgb8) {
        fprintf(stderr, "ERROR: buffer allocation failed\n");
        free(bl_y); free(bl_cb); free(bl_cr); free(el_y); free(el_cb); free(el_cr);
        free(rec_y); free(rec_cb); free(rec_cr); free(p010_y); free(p010_uv);
        free(ab30); free(rgb8);
        av_free(m_cm4); av_free(m);
        return 3;
    }

    for (uint32_t i = 0; i < width * height; i++) bl_y[i] = (uint16_t)(128u + (i % 700u));
    for (uint32_t i = 0; i < cw * ch; i++) { bl_cb[i] = 512u; bl_cr[i] = 512u; }
    for (uint32_t i = 0; i < ew * eh; i++) el_y[i] = 540u;
    for (uint32_t i = 0; i < ecw * ech; i++) { el_cb[i] = 512u; el_cr[i] = 512u; }

    dijun_hdr_frame_420_t bl = {
        .width = width, .height = height, .bit_depth = 10,
        .chroma_loc = DIJUN_CHROMA_LEFT, .y = bl_y, .cb = bl_cb, .cr = bl_cr
    };
    dijun_hdr_frame_420_t el = {
        .width = ew, .height = eh, .bit_depth = 10,
        .chroma_loc = DIJUN_CHROMA_LEFT, .y = el_y, .cb = el_cb, .cr = el_cr
    };
    dijun_hdr_reconstructed_422_t recon = {
        .width = width, .height = height, .bit_depth = 12,
        .is_profile5_ipt = false, .y = rec_y, .cb = rec_cb, .cr = rec_cr
    };

    bool fel_ok = dijun_cb1_reconstruct_fel_frame(m_cm4, m_cm4_bytes, &bl, &el, &recon);

    struct dvbridge_context *dv_ctx = dvbridge_create();
#if defined(UNIOHOS_CB1_ENABLE_XRING_SINK) && UNIOHOS_CB1_ENABLE_XRING_SINK
    const char *sink_name = "xring-o1";
    dijun_hdr_tonemap_cfg_t oled_cfg = {
        .target_peak_nits = 3200.0, .target_black_nits = 0.0,
        .target_gamut = DVBRIDGE_GAMUT_BT2020,
        .enable_cmv29_l2 = true, .enable_cmv40_l3_l8 = true
    };
    dijun_oled_hdr_output_t oled_out;
    memset(&oled_out, 0, sizeof(oled_out));
    oled_out.p010_y = p010_y;
    oled_out.p010_uv = p010_uv;
    oled_out.ab30_pixels = ab30;
    bool oled_ok = fel_ok && dijun_xring_sink_render_oled_peak_hdr(m_cm4, m_cm4_bytes, &recon, &oled_cfg, &oled_out);

    dijun_dp_tunnel_output_t dp_out;
    memset(&dp_out, 0, sizeof(dp_out));
    dp_out.rgb8_pixels = rgb8;
    bool dp_ok = fel_ok && dv_ctx &&
                 dijun_xring_sink_render_dp_tunnel(dv_ctx, m_cm4, m_cm4_bytes, 0.041667,
                                                   &recon, DIJUN_SINK_DP_TV_LED_TUNNEL,
                                                   NULL, true, &dp_out);
    uint32_t crc_ok_pkts = 0;
    bool tunnel_crc_ok = dp_ok &&
                         dijun_xring_sink_verify_rgb8_tunnel_packets(dp_out.rgb8_pixels, width, height,
                                                                     dp_out.packet_count, NULL, &crc_ok_pkts);
#else
    const char *sink_name = "generic";
    dijun_oled_hdr_output_t oled_out;
    dijun_dp_tunnel_output_t dp_out;
    memset(&oled_out, 0, sizeof(oled_out));
    memset(&dp_out, 0, sizeof(dp_out));
    (void)p010_y; (void)p010_uv; (void)ab30; (void)rgb8;
    bool oled_ok = fel_ok;
    bool dp_ok = fel_ok && (dv_ctx != NULL);
    uint32_t crc_ok_pkts = 0;
    bool tunnel_crc_ok = dp_ok;
#endif

    struct pl_cb1_dovi_reference ref;
    char glsl_buf[4096];
    size_t glsl_len = 0;
    if (cb1_master_reference_map(&ref, m_cm4, m_cm4_bytes, true) == CB1_MASTER_READY) {
        glsl_len = dijun_cb1_generate_essl310_fel_shader(&ref, true, glsl_buf, sizeof(glsl_buf));
    }

    printf("UNIOHOS_CB1_HDR_SELFTEST sink=%s tag=%s engine=%s fel_ok=%d cmv40_append=%d "
           "oled_peak_hdr_ok=%d peak_hdr_id=%u dyn_hdr_id=%u dp_tunnel_ok=%d "
           "dp_pkts=%u dp_crc_ok=%u vsif_len=%u essl310_bytes=%zu\n",
           sink_name, dijun_cb1_version_tag(), dijun_cb1_engine_string(),
           fel_ok ? 1 : 0, cm4_st == CB1_CMV40_APPEND ? 1 : 0,
           oled_ok ? 1 : 0, oled_out.peak_hdr_req.feature_id,
           oled_out.dyn_hdr_status_req.feature_id,
           dp_ok ? 1 : 0, dp_out.packet_count, crc_ok_pkts,
           dp_out.vsif_len, glsl_len);

    dvbridge_destroy(dv_ctx);
    free(bl_y); free(bl_cb); free(bl_cr); free(el_y); free(el_cb); free(el_cr);
    free(rec_y); free(rec_cb); free(rec_cr); free(p010_y); free(p010_uv);
    free(ab30); free(rgb8);
    av_free(m_cm4); av_free(m);

    return (fel_ok && oled_ok && dp_ok && tunnel_crc_ok && glsl_len > 200u) ? 0 : 4;
}

static int dump_glsl(bool tunnel)
{
    size_t meta_bytes = 0;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&meta_bytes);
    if (!m) return 1;
    init_synthetic_p7_fel_rpu(m);
    struct pl_cb1_dovi_reference ref;
    if (cb1_master_reference_map(&ref, m, meta_bytes, true) != CB1_MASTER_READY) {
        av_free(m);
        return 2;
    }
    char buf[4096];
    size_t n = dijun_cb1_generate_essl310_fel_shader(&ref, tunnel, buf, sizeof(buf));
    av_free(m);
    if (n == 0) return 3;
    fwrite(buf, 1, n, stdout);
    return 0;
}

int main(int argc, char **argv)
{
    uint32_t width = 128u, height = 64u;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--version") == 0) {
            printf("uniohos_cb1_hdr_cli tag=%s engine=%s\n",
                   dijun_cb1_version_tag(), dijun_cb1_engine_string());
            return 0;
        } else if (strcmp(argv[i], "--dump-glsl") == 0 && i + 1 < argc) {
            return dump_glsl(strcmp(argv[++i], "pack") == 0);
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            width = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            height = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--self-test") == 0) {
            return run_self_test(width, height);
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: uniohos_cb1_hdr_cli [--version|--self-test|--dump-glsl fel|pack] [--width W] [--height H]\n");
            return 0;
        }
    }
    return run_self_test(width, height);
}
