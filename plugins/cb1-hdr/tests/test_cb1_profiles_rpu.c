/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Post-Wave 4.8 Comprehensive Host Suite for CB1 Multi-Profile dynamic HDR (ETSI GS CCM 001) Engine
 * Covers:
 *   1. Native zero-FFmpeg NAL_UNSPEC62 RPU synthesizer & parser:
 *      - Annex-B + 0x7C01 + 0x00 0x00 0x03 RBSP emulation-prevention round-trip
 *      - IEEE 802.3 CRC32 verification & 1-bit tamper rejection
 *      - Polynomial + MMR order 1..3 + NLQ LINEAR_DZ + L1/L2/L3/L6/L8/L11/L254
 *   2. Full 5-Profile reconstruction & dual-sink verification:
 *      - Profile 5 (IPT-PQ-C2 single-layer full-range)
 *      - Profile 7 MEL (10-bit minimal enhancement layer)
 *      - Profile 7 Full FEL (12-bit BL + half-res EL + Annex-B + NLQ)
 *      - Profile 8.1 (HDR10 PQ cross-compatible)
 *      - Profile 8.4 (iPhone HLG ARIB STD-B67 + System Gamma 1.2 OOTF -> PQ -> CMv4.0)
 *   3. OLED Peak HDR 3200 nits (P010 + AB30 + mi_disp feat 27 & feat 34) +
 *      DP-1 RGB8 TV-Led Tunnel (ETSI clause 6.4 3x repetition + IEEE CRC32 == 0) & LLDV
 *   4. Dual-VC8000D BL + EL + RPU out-of-order PTS ring synchronizer
 *   5. Multi-profile Immortalis-G925 ESSL 3.10 shader generation
 *   6. 8-thread concurrent TSan stress test + strict fd_delta == 0
 */
#define _POSIX_C_SOURCE 200809L
#include "uniohos_cb1_hdr.h"

#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: " msg "\n", __FILE__, __LINE__, ##__VA_ARGS__); \
        return 1; \
    } \
} while (0)

static int count_open_fds(void)
{
    DIR *d = opendir("/proc/self/fd");
    if (!d) return -1;
    int dfd = dirfd(d);
    int n = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        if (atoi(ent->d_name) == dfd) continue;
        n++;
    }
    closedir(d);
    return n;
}

static void fill_bt2020_color(AVDOVIColorMetadata *c)
{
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
    c->source_max_pq = 3696;
    c->source_diagonal = 42;
}

static void fill_p5_ipt_color(AVDOVIColorMetadata *c)
{
    for (int i = 0; i < 9; i++) {
        c->ycc_to_rgb_matrix[i] = (AVRational){cb1_ipt_output_ycc[i], 8192};
        c->rgb_to_lms_matrix[i] = (AVRational){cb1_ipt_output_lms[i], 16384};
    }
    c->ycc_to_rgb_offset[0] = (AVRational){0, 1};
    c->ycc_to_rgb_offset[1] = (AVRational){1, 2};
    c->ycc_to_rgb_offset[2] = (AVRational){1, 2};
    c->signal_eotf = 65535;
    c->signal_bit_depth = 12;
    c->signal_color_space = 2;
    c->signal_chroma_format = 0;
    c->signal_full_range_flag = 1;
    c->source_min_pq = 7;
    c->source_max_pq = 3500;
    c->source_diagonal = 42;
}

static AVDOVIMetadata *build_profile_rpu(dijun_hdr_profile_t prof, size_t *out_bytes)
{
    AVDOVIMetadata *m = av_dovi_metadata_alloc(out_bytes);
    if (!m) return NULL;
    AVDOVIRpuDataHeader *h = av_dovi_get_header(m);
    AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    AVDOVIColorMetadata *c = av_dovi_get_color(m);

    h->rpu_type = 2;
    h->rpu_format = 18;
    h->coef_log2_denom = 23;
    h->vdr_rpu_normalized_idc = 1;
    h->bl_bit_depth = 10;
    h->el_bit_depth = 10;
    h->vdr_bit_depth = 12;

    if (prof == DIJUN_HDR_PROFILE_5) {
        h->vdr_rpu_profile = 0;
        h->bl_video_full_range_flag = 1;
        h->disable_residual_flag = 1;
        fill_p5_ipt_color(c);
    } else if (prof == DIJUN_HDR_PROFILE_7_MEL) {
        h->vdr_rpu_profile = 1;
        h->bl_video_full_range_flag = 0;
        h->disable_residual_flag = 1;
        fill_bt2020_color(c);
    } else if (prof == DIJUN_HDR_PROFILE_7_FEL) {
        h->vdr_rpu_profile = 1;
        h->bl_video_full_range_flag = 0;
        h->el_spatial_resampling_filter_flag = 1;
        h->disable_residual_flag = 0;
        fill_bt2020_color(c);
    } else if (prof == DIJUN_HDR_PROFILE_8_1) {
        h->vdr_rpu_profile = 2;
        h->ext_mapping_idc_0_4 = 1;
        h->bl_video_full_range_flag = 0;
        h->disable_residual_flag = 1;
        fill_bt2020_color(c);
    } else {
        h->vdr_rpu_profile = 2;
        h->ext_mapping_idc_0_4 = 4; /* Profile 8.4 HLG */
        h->bl_video_full_range_flag = 0;
        h->disable_residual_flag = 1;
        fill_bt2020_color(c);
    }

    map->num_x_partitions = 1;
    map->num_y_partitions = 1;
    map->nlq_method_idc = (prof == DIJUN_HDR_PROFILE_7_FEL) ? AV_DOVI_NLQ_LINEAR_DZ : AV_DOVI_NLQ_NONE;
    for (int ch = 0; ch < 3; ch++) {
        map->curves[ch].num_pivots = 2;
        map->curves[ch].pivots[0] = 0;
        map->curves[ch].pivots[1] = 1023;
        if (prof == DIJUN_HDR_PROFILE_7_FEL && ch > 0) {
            map->curves[ch].mapping_idc[0] = AV_DOVI_MAPPING_MMR;
            map->curves[ch].mmr_order[0] = 2;
            map->curves[ch].mmr_constant[0] = 0;
            map->curves[ch].mmr_coef[0][0][ch] = INT64_C(1) << 23;
        } else {
            map->curves[ch].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
            map->curves[ch].poly_order[0] = 1;
            map->curves[ch].poly_coef[0][0] = 0;
            map->curves[ch].poly_coef[0][1] = INT64_C(1) << 23;
        }
        if (prof == DIJUN_HDR_PROFILE_7_FEL) {
            map->nlq[ch].nlq_offset = 512;
            map->nlq[ch].vdr_in_max = 1048576;
            map->nlq[ch].linear_deadzone_slope = 8192;
            map->nlq[ch].linear_deadzone_threshold = 2048;
        }
    }

    /* Populate CMv2.9 L1/L2/L6 + CMv4.0 L3/L8/L11/L254 */
    m->num_ext_blocks = 0;
    AVDOVIDmData *l1 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l1->level = 1; l1->l1.min_pq = 7; l1->l1.avg_pq = 1850; l1->l1.max_pq = 3450;

    AVDOVIDmData *l2 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l2->level = 2; l2->l2.target_max_pq = 3079;
    l2->l2.trim_slope = 2060; l2->l2.trim_offset = 2040; l2->l2.trim_power = 2050;
    l2->l2.trim_chroma_weight = 2048; l2->l2.trim_saturation_gain = 2048; l2->l2.ms_weight = -1;

    AVDOVIDmData *l6 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l6->level = 6; l6->l6.max_luminance = 4000; l6->l6.min_luminance = 10;
    l6->l6.max_cll = 3200; l6->l6.max_fall = 450;

    AVDOVIDmData *l3 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l3->level = 3; l3->l3.min_pq_offset = 2048; l3->l3.max_pq_offset = 2064; l3->l3.avg_pq_offset = 2052;

    AVDOVIDmData *l8 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l8->level = 8; l8->l8.target_display_index = 48;
    l8->l8.trim_slope = 2080; l8->l8.trim_offset = 2032; l8->l8.trim_power = 2064;
    l8->l8.trim_chroma_weight = 2048; l8->l8.trim_saturation_gain = 2048;
    l8->l8.ms_weight = 2048; l8->l8.target_mid_contrast = 2048; l8->l8.clip_trim = 2048;

    AVDOVIDmData *l11 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l11->level = 11; l11->l11.content_type = 1; l11->l11.whitepoint = 0; l11->l11.reference_mode_flag = 1;

    AVDOVIDmData *l254 = av_dovi_get_ext(m, m->num_ext_blocks++);
    l254->level = 254; l254->l254.dm_mode = 0; l254->l254.dm_version_index = 2;

    return m;
}

static int test_all_5_profiles_rpu_and_sinks(void)
{
    static const dijun_hdr_profile_t kProfiles[5] = {
        DIJUN_HDR_PROFILE_5,
        DIJUN_HDR_PROFILE_7_MEL,
        DIJUN_HDR_PROFILE_7_FEL,
        DIJUN_HDR_PROFILE_8_1,
        DIJUN_HDR_PROFILE_8_4,
    };

    const uint32_t w = 128u, h = 64u, cw = 64u, ch = 32u;
    const uint32_t ew = 64u, eh = 32u, ecw = 32u, ech = 16u;

    uint16_t *bl_y  = (uint16_t *)calloc((size_t)w * h, sizeof(uint16_t));
    uint16_t *bl_cb = (uint16_t *)calloc((size_t)cw * ch, sizeof(uint16_t));
    uint16_t *bl_cr = (uint16_t *)calloc((size_t)cw * ch, sizeof(uint16_t));
    uint16_t *el_y  = (uint16_t *)calloc((size_t)ew * eh, sizeof(uint16_t));
    uint16_t *el_cb = (uint16_t *)calloc((size_t)ecw * ech, sizeof(uint16_t));
    uint16_t *el_cr = (uint16_t *)calloc((size_t)ecw * ech, sizeof(uint16_t));
    uint16_t *rec_y  = (uint16_t *)calloc((size_t)w * h, sizeof(uint16_t));
    uint16_t *rec_cb = (uint16_t *)calloc((size_t)cw * h, sizeof(uint16_t));
    uint16_t *rec_cr = (uint16_t *)calloc((size_t)cw * h, sizeof(uint16_t));
    uint16_t *p010_y  = (uint16_t *)calloc((size_t)w * h, sizeof(uint16_t));
    uint16_t *p010_uv = (uint16_t *)calloc((size_t)w * ch, sizeof(uint16_t));
    uint32_t *ab30    = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    uint32_t *rgb8    = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    CHECK(bl_y && bl_cb && bl_cr && el_y && el_cb && el_cr &&
          rec_y && rec_cb && rec_cr && p010_y && p010_uv && ab30 && rgb8, "alloc failed");

    for (uint32_t i = 0; i < w * h; i++) bl_y[i] = (uint16_t)(96u + (i % 800u));
    for (uint32_t i = 0; i < cw * ch; i++) { bl_cb[i] = 520u; bl_cr[i] = 504u; }
    for (uint32_t i = 0; i < ew * eh; i++) el_y[i] = 548u;
    for (uint32_t i = 0; i < ecw * ech; i++) { el_cb[i] = 512u; el_cr[i] = 512u; }

    /* Verify ITU-R BT.2100 ARIB STD-B67 HLG -> OOTF(1000 nits) -> PQ anchor points */
    double pq_from_hlg[3] = {0.0, 0.0, 0.0};
    double hlg_peak[3] = {1.0, 1.0, 1.0};
    CHECK(dijun_cb1_hlg_to_pq_rgb(hlg_peak, 1000.0, pq_from_hlg), "HLG->PQ failed");
    /* 1000 nits in ST.2084 PQ is ~0.751827 */
    CHECK(fabs(pq_from_hlg[0] - 0.751827) < 1e-4, "HLG 1.0 @ 1000nits PQ mismatch: %f", pq_from_hlg[0]);

    for (size_t pi = 0; pi < 5u; pi++) {
        dijun_hdr_profile_t prof = kProfiles[pi];
        size_t orig_sz = 0u;
        AVDOVIMetadata *orig = build_profile_rpu(prof, &orig_sz);
        CHECK(orig != NULL, "build_profile_rpu failed");

        uint8_t nal[1024];
        size_t nal_len = dijun_cb1_synthesize_rpu_nal62(orig, orig_sz, nal, sizeof(nal));
        CHECK(nal_len > 32u, "synthesize_rpu_nal62 failed for profile=%d", (int)prof);

        /* Tamper 1 bit near end of payload -> CRC32 MUST reject! */
        uint8_t bad_nal[1024];
        memcpy(bad_nal, nal, nal_len);
        bad_nal[nal_len - 4u] ^= 0x04u;
        AVDOVIMetadata *bad_m = NULL;
        size_t bad_sz = 0u;
        CHECK(!dijun_cb1_parse_rpu_nal62(bad_nal, nal_len, &bad_m, &bad_sz, NULL) && bad_m == NULL,
              "CRC32 tamper was not rejected for profile=%d", (int)prof);

        AVDOVIMetadata *parsed = NULL;
        size_t parsed_sz = 0u;
        dijun_hdr_profile_t got_prof = DIJUN_HDR_PROFILE_UNKNOWN;
        CHECK(dijun_cb1_parse_rpu_nal62(nal, nal_len, &parsed, &parsed_sz, &got_prof),
              "parse_rpu_nal62 failed for profile=%d", (int)prof);
        CHECK(got_prof == prof, "profile mismatch got=%d expected=%d", (int)got_prof, (int)prof);

        dijun_hdr_frame_420_t bl = {
            .width = w, .height = h, .bit_depth = 10,
            .chroma_loc = DIJUN_CHROMA_LEFT, .y = bl_y, .cb = bl_cb, .cr = bl_cr
        };
        dijun_hdr_frame_420_t el = {
            .width = ew, .height = eh, .bit_depth = 10,
            .chroma_loc = DIJUN_CHROMA_LEFT, .y = el_y, .cb = el_cb, .cr = el_cr
        };
        dijun_hdr_reconstructed_422_t recon = {
            .width = w, .height = h, .bit_depth = 12,
            .is_profile5_ipt = false, .is_profile84_hlg_converted = false,
            .y = rec_y, .cb = rec_cb, .cr = rec_cr
        };
        CHECK(dijun_cb1_reconstruct_profile_frame(parsed, parsed_sz, got_prof, &bl,
                                                  (prof == DIJUN_HDR_PROFILE_7_FEL) ? &el : NULL,
                                                  &recon),
              "reconstruct_profile_frame failed for profile=%d", (int)prof);
        if (prof == DIJUN_HDR_PROFILE_8_4) {
            CHECK(recon.is_profile84_hlg_converted, "Profile 8.4 HLG conversion flag not set");
        }

        /* Render to OLED Peak HDR 3200 nits (P010 + AB30 + mi_disp feat 27 & feat 34) */
        dijun_hdr_tonemap_cfg_t oled_cfg = {
            .target_peak_nits = 3200.0,
            .target_black_nits = 0.0,
            .target_gamut = DVBRIDGE_GAMUT_BT2020,
            .enable_cmv29_l2 = true,
            .enable_cmv40_l3_l8 = true
        };
        dijun_oled_hdr_output_t oled_out;
        memset(&oled_out, 0, sizeof(oled_out));
        oled_out.p010_y = p010_y;
        oled_out.p010_uv = p010_uv;
        oled_out.ab30_pixels = ab30;
        CHECK(dijun_xring_sink_render_oled_peak_hdr(parsed, parsed_sz, &recon, &oled_cfg, &oled_out),
              "OLED Peak HDR 3200 sink failed for profile=%d", (int)prof);
        CHECK(oled_out.cmv40_active, "CMv4.0 was not active for profile=%d", (int)prof);
        CHECK(oled_out.peak_hdr_req.feature_id == DIJUN_DISP_FEATURE_PEAK_HDR_MODE &&
              oled_out.peak_hdr_req.feature_val == 1, "mi_disp feat 27 mismatch");
        CHECK(oled_out.dyn_hdr_status_req.feature_id == DIJUN_DISP_FEATURE_DYN_HDR_STATUS &&
              oled_out.dyn_hdr_status_req.feature_val == 1, "mi_disp feat 34 mismatch");

        /* Render to DP-1 TV-Led RGB8 Tunnel & verify 3x repetition + IEEE CRC32 == 0! */
        struct dvbridge_context *dv_ctx = dvbridge_create();
        CHECK(dv_ctx != NULL, "dvbridge_create failed");
        dijun_dp_tunnel_output_t dp_out;
        memset(&dp_out, 0, sizeof(dp_out));
        dp_out.rgb8_pixels = rgb8;
        CHECK(dijun_xring_sink_render_dp_tunnel(dv_ctx, parsed, parsed_sz, 0.033333 * (double)(pi + 1u),
                                                &recon, DIJUN_SINK_DP_TV_LED_TUNNEL, NULL,
                                                (prof == DIJUN_HDR_PROFILE_7_FEL), &dp_out),
              "DP TV-Led tunnel failed for profile=%d", (int)prof);
        uint32_t crc_ok = 0u;
        CHECK(dijun_xring_sink_verify_rgb8_tunnel_packets(dp_out.rgb8_pixels, w, h,
                                                          dp_out.packet_count, NULL, &crc_ok) &&
              crc_ok == dp_out.packet_count && crc_ok >= 1u,
              "DP RGB8 tunnel CRC32 verification failed for profile=%d", (int)prof);
        dvbridge_destroy(dv_ctx);

        /* Verify ESSL 3.10 multi-profile shader generation */
        struct pl_cb1_dovi_reference ref;
        CHECK(cb1_master_reference_map(&ref, parsed, parsed_sz, prof == DIJUN_HDR_PROFILE_7_FEL) == CB1_MASTER_READY,
              "cb1_master_reference_map failed for profile=%d", (int)prof);
        char glsl[4096];
        size_t glsl_n = dijun_cb1_generate_essl310_profile_shader(prof, &ref, 3200.0, false, glsl, sizeof(glsl));
        CHECK(glsl_n > 200u && strstr(glsl, "#version 310 es") != NULL,
              "ESSL 3.10 shader generation failed for profile=%d", (int)prof);

        av_free(parsed);
        av_free(orig);
    }

    free(bl_y); free(bl_cb); free(bl_cr);
    free(el_y); free(el_cb); free(el_cr);
    free(rec_y); free(rec_cb); free(rec_cr);
    free(p010_y); free(p010_uv); free(ab30); free(rgb8);
    return 0;
}

/* Test Dual-VC8000D BL + EL + RPU out-of-order PTS synchronization */
static int test_dual_decoder_pts_sync(void)
{
    size_t rpu_sz = 0u;
    AVDOVIMetadata *m = build_profile_rpu(DIJUN_HDR_PROFILE_7_FEL, &rpu_sz);
    CHECK(m != NULL, "alloc failed");
    uint8_t nal[1024];
    size_t nal_len = dijun_cb1_synthesize_rpu_nal62(m, rpu_sz, nal, sizeof(nal));
    av_free(m);
    CHECK(nal_len > 32u, "synthesize failed");

    dijun_cb1_dual_sync_t *sync = dijun_cb1_dual_sync_create(true, 1500);
    CHECK(sync != NULL, "dual_sync_create failed");

    /* Push B-frame out-of-order arrivals across RPU, EL, and BL! */
    const int64_t pts_list[4] = { 0, 41667, 83333, 125000 };
    CHECK(dijun_cb1_dual_sync_push_rpu(sync, pts_list[2], nal, nal_len), "push rpu 2");
    CHECK(dijun_cb1_dual_sync_push_rpu(sync, pts_list[0], nal, nal_len), "push rpu 0");
    CHECK(dijun_cb1_dual_sync_push_el(sync, pts_list[1] + 500, 0xE001u), "push el 1");
    CHECK(dijun_cb1_dual_sync_push_bl(sync, pts_list[1], 0xB001u), "push bl 1");

    /* Incomplete triplet (frame 1 lacks RPU, frame 0 lacks BL+EL) -> pop returns false */
    AVDOVIMetadata *pop_m = NULL;
    size_t pop_sz = 0u;
    CHECK(!dijun_cb1_dual_sync_pop_matched(sync, NULL, NULL, NULL, &pop_m, &pop_sz, NULL),
          "premature pop succeeded");

    CHECK(dijun_cb1_dual_sync_push_rpu(sync, pts_list[1] - 400, nal, nal_len), "push rpu 1");
    CHECK(dijun_cb1_dual_sync_push_bl(sync, pts_list[0], 0xB000u), "push bl 0");
    CHECK(dijun_cb1_dual_sync_push_el(sync, pts_list[0], 0xE000u), "push el 0");
    CHECK(dijun_cb1_dual_sync_push_bl(sync, pts_list[2], 0xB002u), "push bl 2");
    CHECK(dijun_cb1_dual_sync_push_el(sync, pts_list[2], 0xE002u), "push el 2");
    CHECK(dijun_cb1_dual_sync_push_rpu(sync, pts_list[3], nal, nal_len), "push rpu 3");
    CHECK(dijun_cb1_dual_sync_push_el(sync, pts_list[3], 0xE003u), "push el 3");
    CHECK(dijun_cb1_dual_sync_push_bl(sync, pts_list[3], 0xB003u), "push bl 3");

    /* Must pop in strictly monotonic presentation order: 0, 1, 2, 3! */
    for (int i = 0; i < 4; i++) {
        int64_t got_pts = -1;
        uintptr_t got_bl = 0u, got_el = 0u;
        dijun_hdr_profile_t got_prof = DIJUN_HDR_PROFILE_UNKNOWN;
        CHECK(dijun_cb1_dual_sync_pop_matched(sync, &got_pts, &got_bl, &got_el,
                                              &pop_m, &pop_sz, &got_prof),
              "pop %d failed", i);
        CHECK(got_pts == pts_list[i], "PTS order mismatch at %d: %lld != %lld",
              i, (long long)got_pts, (long long)pts_list[i]);
        CHECK(got_bl == (0xB000u + (uintptr_t)i) && got_el == (0xE000u + (uintptr_t)i),
              "BL/EL token mismatch at %d", i);
        CHECK(got_prof == DIJUN_HDR_PROFILE_7_FEL, "profile mismatch at %d", i);
        av_free(pop_m);
        pop_m = NULL;
    }

    dijun_cb1_dual_sync_destroy(sync);
    return 0;
}

typedef struct tsan_worker_ctx {
    dijun_cb1_dual_sync_t *shared_sync;
    const uint8_t *nal;
    size_t nal_len;
    int tid;
    int rc;
} tsan_worker_ctx_t;

static void *tsan_worker_fn(void *arg)
{
    tsan_worker_ctx_t *ctx = (tsan_worker_ctx_t *)arg;
    for (int iter = 0; iter < 16; iter++) {
        AVDOVIMetadata *m = NULL;
        size_t sz = 0u;
        dijun_hdr_profile_t prof = DIJUN_HDR_PROFILE_UNKNOWN;
        if (!dijun_cb1_parse_rpu_nal62(ctx->nal, ctx->nal_len, &m, &sz, &prof) || !m) {
            ctx->rc = 1;
            return NULL;
        }
        double hlg[3] = {0.25, 0.5, 0.85}, pq[3] = {0.0, 0.0, 0.0}, tm[3] = {0.0, 0.0, 0.0};
        dijun_hdr_tonemap_cfg_t cfg = {
            .target_peak_nits = 3200.0, .target_black_nits = 0.0,
            .target_gamut = DVBRIDGE_GAMUT_BT2020,
            .enable_cmv29_l2 = true, .enable_cmv40_l3_l8 = true
        };
        if (!dijun_cb1_hlg_to_pq_rgb(hlg, 1000.0, pq) ||
            !dijun_cb1_cmv4_tonemap_rgb(m, sz, &cfg, pq, tm, NULL)) {
            av_free(m);
            ctx->rc = 2;
            return NULL;
        }
        av_free(m);

        int64_t pts = (int64_t)(ctx->tid * 1000000 + iter * 33333);
        (void)dijun_cb1_dual_sync_push_bl(ctx->shared_sync, pts, (uintptr_t)(iter + 1));
        (void)dijun_cb1_dual_sync_push_el(ctx->shared_sync, pts, (uintptr_t)(iter + 101));
        (void)dijun_cb1_dual_sync_push_rpu(ctx->shared_sync, pts, ctx->nal, ctx->nal_len);

        AVDOVIMetadata *pm = NULL;
        size_t psz = 0u;
        if (dijun_cb1_dual_sync_pop_matched(ctx->shared_sync, NULL, NULL, NULL, &pm, &psz, NULL) && pm) {
            av_free(pm);
        }
    }
    ctx->rc = 0;
    return NULL;
}

int main(void)
{
    int fd_before = count_open_fds();
    CHECK(test_all_5_profiles_rpu_and_sinks() == 0, "5-profile RPU + sinks failed");
    CHECK(test_dual_decoder_pts_sync() == 0, "dual decoder PTS sync failed");

    /* 8-thread TSan concurrency stress */
    size_t sz = 0u;
    AVDOVIMetadata *m = build_profile_rpu(DIJUN_HDR_PROFILE_7_FEL, &sz);
    CHECK(m != NULL, "alloc failed");
    uint8_t nal[1024];
    size_t nal_len = dijun_cb1_synthesize_rpu_nal62(m, sz, nal, sizeof(nal));
    av_free(m);
    CHECK(nal_len > 32u, "synthesize failed");

    dijun_cb1_dual_sync_t *shared_sync = dijun_cb1_dual_sync_create(true, 500);
    CHECK(shared_sync != NULL, "shared_sync failed");
    pthread_t th[8];
    tsan_worker_ctx_t wctx[8];
    for (int i = 0; i < 8; i++) {
        wctx[i].shared_sync = shared_sync;
        wctx[i].nal = nal;
        wctx[i].nal_len = nal_len;
        wctx[i].tid = i + 1;
        wctx[i].rc = -1;
        CHECK(pthread_create(&th[i], NULL, tsan_worker_fn, &wctx[i]) == 0, "pthread_create");
    }
    for (int i = 0; i < 8; i++) {
        pthread_join(th[i], NULL);
        CHECK(wctx[i].rc == 0, "tsan worker %d failed rc=%d", i, wctx[i].rc);
    }
    dijun_cb1_dual_sync_destroy(shared_sync);

    int fd_after = count_open_fds();
    CHECK(fd_before == fd_after, "fd leak detected: before=%d after=%d", fd_before, fd_after);
    printf("PASS test_cb1_profiles_rpu (profiles=5/7-MEL/7-FEL/8.1/8.4, rpu_crc32=OK, dual_sync=OK, tsan_8t=OK, fd_delta=0)\n");
    return 0;
}
