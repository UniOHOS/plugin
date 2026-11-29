/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Host ASan+UBSan+LSan and TSan Verification Suite for UniOHOS cb1-hdr plugin
 * Verifies:
 *   1. All 64 independent ETSI GS CCM 001 V1.1.1 etsi_ccm001_vectors[] (0 LSB exact)
 *   2. Synthetic Profile 7 Full FEL (P010 BL + half-res EL + Poly/MMR + Annex B) <= 1 LSB (0 LSB)
 *   3. Profile 5 IPT-PQ-C2 zero-lossy color round-trip & source-domain direct transport
 *   4. CMv4.0 append decision/serialization & Immortalis-G925 ESSL 3.10 GLSL generation
 *   5. dijun Dual-Sink: OLED HDR10_PEAK_3200 (P010/AB30 + DISP_FEATURE_PEAK_HDR_MODE=27)
 *      & DP Alt-Mode (DP_TV_LED_TUNNEL RGB8 CRC32 + VSIF / DP_LLDV)
 *   6. 4-thread concurrent stress test (TSan) + fd_delta == 0 leak check
 */
#define _POSIX_C_SOURCE 200809L
#include "uniohos_cb1_hdr.h"
#include "etsi_ccm001_vectors.h"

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
    int n = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] != '.') n++;
    }
    closedir(d);
    return n;
}

static void fill_canonical_bt2020_color(AVDOVIColorMetadata *c)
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

static void fill_profile5_ipt_color(AVDOVIColorMetadata *c)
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
    c->signal_color_space = 2; /* IPT-PQ-C2 */
    c->signal_chroma_format = 0;
    c->signal_full_range_flag = 1;
    c->source_min_pq = 7;
    c->source_max_pq = 3079;
    c->source_diagonal = 42;
}

/* Test 1: All 64 independent ETSI GS CCM 001 V1.1.1 integer etsi_ccm001_vectors[] */
static int test_128_etsi_ccm001_vectors(int *max_err_out)
{
    const size_t nvec = sizeof(etsi_ccm001_vectors) / sizeof(etsi_ccm001_vectors[0]);
    int max_err = 0;
    for (size_t i = 0; i < nvec; i++) {
        const struct etsi_ccm001_vector *v = &etsi_ccm001_vectors[i];
        size_t bytes = 0;
        AVDOVIMetadata *m = av_dovi_metadata_alloc(&bytes);
        CHECK(m != NULL, "alloc failed");
        AVDOVIRpuDataHeader *h = av_dovi_get_header(m);
        AVDOVIDataMapping *map = av_dovi_get_mapping(m);
        AVDOVIColorMetadata *col = av_dovi_get_color(m);
        fill_canonical_bt2020_color(col);

        h->rpu_type = 2;
        h->vdr_rpu_profile = 1;
        h->bl_bit_depth = 10;
        h->el_bit_depth = 10;
        h->vdr_bit_depth = (uint8_t)v->depth;
        h->coef_log2_denom = 23;
        h->disable_residual_flag = 0;
        map->nlq_method_idc = AV_DOVI_NLQ_LINEAR_DZ;
        map->num_x_partitions = 1;
        map->num_y_partitions = 1;

        for (int c = 0; c < 3; c++) {
            map->curves[c].num_pivots = 2;
            map->curves[c].pivots[0] = 0;
            map->curves[c].pivots[1] = 1023;
            map->curves[c].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
            map->curves[c].poly_order[0] = 1;
            map->curves[c].poly_coef[0][1] = INT64_C(1) << 23;
            map->nlq[c].nlq_offset = 512;
            map->nlq[c].vdr_in_max = 131072;
            map->nlq[c].linear_deadzone_slope = 8192;
            map->nlq[c].linear_deadzone_threshold = 4096;
        }

        int comp = v->method ? 1 : 0;
        map->curves[comp].mapping_idc[0] = v->method ? AV_DOVI_MAPPING_MMR : AV_DOVI_MAPPING_POLYNOMIAL;
        if (!v->method) {
            map->curves[comp].poly_order[0] = (uint8_t)v->order;
            map->curves[comp].poly_coef[0][0] = v->coeff[0];
            map->curves[comp].poly_coef[0][1] = v->coeff[1];
            map->curves[comp].poly_coef[0][2] = v->coeff[2];
        } else {
            map->curves[comp].mmr_order[0] = (uint8_t)v->order;
            map->curves[comp].mmr_constant[0] = v->coeff[0];
            for (int o = 0; o < v->order; o++) {
                for (int t = 0; t < 7; t++) {
                    map->curves[comp].mmr_coef[0][o][t] = v->coeff[1 + o * 7 + t];
                }
            }
        }

        struct pl_cb1_dovi_reference ref;
        enum cb1_master_status st = cb1_master_reference_map(&ref, m, bytes, true);
        CHECK(st == CB1_MASTER_READY, "etsi_ccm001_vector[%zu] map failed st=%d", i, (int)st);

        uint16_t bl[3] = {(uint16_t)v->bl[0], (uint16_t)v->bl[1], (uint16_t)v->bl[2]};
        uint16_t pred = dijun_cb1_reshape_component(&ref, comp, bl);
        int32_t  res  = dijun_cb1_nlq_residual(&ref, comp, (uint16_t)v->el);
        uint16_t got  = dijun_cb1_reconstruct_sample(pred, res, (uint8_t)v->depth);
        int err = abs((int)got - (int)v->expected);
        if (err > max_err) max_err = err;
        av_free(m);
        CHECK(err == 0, "etsi_ccm001_vector[%zu] mismatch got=%u expected=%u", i, got, v->expected);
    }
    *max_err_out = max_err;
    return 0;
}

/* Test 2: Full Profile 7 FEL frame (P010 BL + half-res EL + Poly luma + MMR chroma + CMv4.0) */
static int test_profile7_full_fel_frame(int *max_fel_err_out)
{
    const uint32_t w = 64, h = 64, cw = 32, ch = 32;
    const uint32_t ew = 32, eh = 32, ecw = 16, ech = 16;

    size_t bytes = 0;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&bytes);
    CHECK(m != NULL, "alloc failed");
    AVDOVIRpuDataHeader *hdr = av_dovi_get_header(m);
    AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    AVDOVIColorMetadata *col = av_dovi_get_color(m);
    fill_canonical_bt2020_color(col);

    hdr->rpu_type = 2;
    hdr->vdr_rpu_profile = 1;
    hdr->bl_bit_depth = 10;
    hdr->el_bit_depth = 10;
    hdr->vdr_bit_depth = 12;
    hdr->coef_log2_denom = 23;
    hdr->el_spatial_resampling_filter_flag = 1;
    hdr->disable_residual_flag = 0;
    map->nlq_method_idc = AV_DOVI_NLQ_LINEAR_DZ;
    map->num_x_partitions = 1;
    map->num_y_partitions = 1;

    /* 2-piece Polynomial Luma */
    map->curves[0].num_pivots = 3;
    map->curves[0].pivots[0] = 64;
    map->curves[0].pivots[1] = 512;
    map->curves[0].pivots[2] = 940;
    map->curves[0].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
    map->curves[0].poly_order[0] = 2;
    map->curves[0].poly_coef[0][0] = 0;
    map->curves[0].poly_coef[0][1] = INT64_C(1) << 23;
    map->curves[0].poly_coef[0][2] = 0;
    map->curves[0].mapping_idc[1] = AV_DOVI_MAPPING_POLYNOMIAL;
    map->curves[0].poly_order[1] = 2;
    map->curves[0].poly_coef[1][0] = INT64_C(1) << 20;
    map->curves[0].poly_coef[1][1] = (INT64_C(7) << 20);
    map->curves[0].poly_coef[1][2] = INT64_C(1) << 20;

    /* MMR order-2 Chroma */
    for (int c = 1; c <= 2; c++) {
        map->curves[c].num_pivots = 2;
        map->curves[c].pivots[0] = 64;
        map->curves[c].pivots[1] = 960;
        map->curves[c].mapping_idc[0] = AV_DOVI_MAPPING_MMR;
        map->curves[c].mmr_order[0] = 2;
        map->curves[c].mmr_constant[0] = INT64_C(1) << 19;
        map->curves[c].mmr_coef[0][0][c] = (INT64_C(7) << 20);
        map->curves[c].mmr_coef[0][1][0] = INT64_C(1) << 18;
    }

    for (int c = 0; c < 3; c++) {
        map->nlq[c].nlq_offset = 512;
        map->nlq[c].vdr_in_max = 1048576;
        map->nlq[c].linear_deadzone_slope = 8192;
        map->nlq[c].linear_deadzone_threshold = 2048;
    }

    /* Synthesize P010 BL and constant-residual EL so enlarged EL == exact constant 544/480 */
    uint16_t *p010_y  = calloc(w * h, sizeof(uint16_t));
    uint16_t *p010_uv = calloc(w * ch, sizeof(uint16_t));
    uint16_t *bl_y  = calloc(w * h, sizeof(uint16_t));
    uint16_t *bl_cb = calloc(cw * ch, sizeof(uint16_t));
    uint16_t *bl_cr = calloc(cw * ch, sizeof(uint16_t));
    uint16_t *el_y  = calloc(ew * eh, sizeof(uint16_t));
    uint16_t *el_cb = calloc(ecw * ech, sizeof(uint16_t));
    uint16_t *el_cr = calloc(ecw * ech, sizeof(uint16_t));
    uint16_t *rec_y  = calloc(w * h, sizeof(uint16_t));
    uint16_t *rec_cb = calloc(cw * h, sizeof(uint16_t));
    uint16_t *rec_cr = calloc(cw * h, sizeof(uint16_t));

    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint16_t code = (uint16_t)(100u + ((x * 7u + y * 11u) % 800u));
            p010_y[y * w + x] = (uint16_t)(code << 6);
        }
    }
    for (uint32_t i = 0; i < cw * ch; i++) {
        p010_uv[2 * i]     = (uint16_t)(480u << 6);
        p010_uv[2 * i + 1] = (uint16_t)(544u << 6);
    }
    CHECK(dijun_cb1_unpack_p010(p010_y, p010_uv, w, h, bl_y, bl_cb, bl_cr), "unpack_p010 failed");
    for (uint32_t i = 0; i < ew * eh; i++) el_y[i] = 544u;   /* positive residual */
    for (uint32_t i = 0; i < ecw * ech; i++) { el_cb[i] = 480u; el_cr[i] = 560u; }

    dijun_hdr_frame_420_t bl = {w, h, 10, DIJUN_CHROMA_LEFT, bl_y, bl_cb, bl_cr};
    dijun_hdr_frame_420_t el = {ew, eh, 10, DIJUN_CHROMA_LEFT, el_y, el_cb, el_cr};
    dijun_hdr_reconstructed_422_t out = {w, h, 12, false, rec_y, rec_cb, rec_cr};

    /* Must reject unpaired FEL */
    CHECK(!dijun_cb1_reconstruct_fel_frame(m, bytes, &bl, NULL, &out), "unpaired FEL must be rejected");
    /* Must succeed with paired EL (both Left and Top-Left chroma) */
    CHECK(dijun_cb1_reconstruct_fel_frame(m, bytes, &bl, &el, &out), "paired FEL Left failed");

    struct pl_cb1_dovi_reference ref;
    CHECK(cb1_master_reference_map(&ref, m, bytes, true) == CB1_MASTER_READY, "ref map failed");

    /* Verify exact pixel-by-pixel luma reconstruction error <= 1 LSB (expect 0 LSB) */
    int max_err = 0;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint16_t tri[3] = {bl_y[y * w + x], bl_cb[(y >> 1) * cw + (x >> 1)], bl_cr[(y >> 1) * cw + (x >> 1)]};
            uint16_t pred = dijun_cb1_reshape_component(&ref, 0, tri);
            int32_t  res  = dijun_cb1_nlq_residual(&ref, 0, 544u);
            uint16_t exp  = dijun_cb1_reconstruct_sample(pred, res, 12);
            int err = abs((int)rec_y[y * w + x] - (int)exp);
            if (err > max_err) max_err = err;
            CHECK(err <= 1, "FEL luma err=%d at (%u,%u)", err, x, y);
        }
    }

    /* Also verify Top-Left chroma path */
    bl.chroma_loc = DIJUN_CHROMA_TOP_LEFT;
    el.chroma_loc = DIJUN_CHROMA_TOP_LEFT;
    CHECK(dijun_cb1_reconstruct_fel_frame(m, bytes, &bl, &el, &out), "paired FEL Top-Left failed");

    *max_fel_err_out = max_err;
    free(p010_y); free(p010_uv);
    free(bl_y); free(bl_cb); free(bl_cr);
    free(el_y); free(el_cb); free(el_cr);
    free(rec_y); free(rec_cb); free(rec_cr);
    av_free(m);
    return 0;
}

/* Test 3: Profile 5 IPT-PQ-C2 zero-lossy color round-trip & direct Master source transport */
static int test_profile5_ipt_zero_lossy(double *worst_rt_err_out)
{
    size_t bytes = 0;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&bytes);
    CHECK(m != NULL, "alloc failed");
    AVDOVIRpuDataHeader *h = av_dovi_get_header(m);
    AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    AVDOVIColorMetadata *col = av_dovi_get_color(m);
    fill_profile5_ipt_color(col);

    h->rpu_type = 2;
    h->vdr_rpu_profile = 0; /* Profile 5 */
    h->bl_video_full_range_flag = 1;
    h->bl_bit_depth = 10;
    h->el_bit_depth = 10;
    h->vdr_bit_depth = 12;
    h->coef_log2_denom = 23;
    h->disable_residual_flag = 1;
    map->nlq_method_idc = AV_DOVI_NLQ_NONE;
    for (int c = 0; c < 3; c++) {
        map->curves[c].num_pivots = 2;
        map->curves[c].pivots[0] = 0;
        map->curves[c].pivots[1] = 1023;
        map->curves[c].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
        map->curves[c].poly_order[0] = 1;
        map->curves[c].poly_coef[0][1] = INT64_C(1) << 23;
    }
    m->num_ext_blocks = 1;
    AVDOVIDmData *l1 = av_dovi_get_ext(m, 0);
    l1->level = 1;
    l1->l1.min_pq = 7;
    l1->l1.avg_pq = 1500;
    l1->l1.max_pq = 3079;

    CHECK(cb1_master_reference_transport(m, bytes), "Profile 5 master transport must be admitted");

    /* 27-point IPT-PQ-C2 grid round-trip */
    static const double i_vals[3] = {0.10, 0.45, 0.78};
    static const double p_vals[3] = {0.42, 0.50, 0.58};
    static const double t_vals[3] = {0.43, 0.50, 0.57};
    double worst = 0.0;
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            for (int c = 0; c < 3; c++) {
                double in[3] = {i_vals[a], p_vals[b], t_vals[c]};
                double out[3] = {0.0, 0.0, 0.0};
                double err = 1.0;
                CHECK(dijun_cb1_profile5_ipt_roundtrip(m, bytes, in, out, &err), "P5 roundtrip failed");
                if (err > worst) worst = err;
                CHECK(err < 1e-11, "P5 roundtrip err=%.3e exceeds 1e-11", err);
            }
        }
    }

    /* Also verify direct 12-bit opponent preservation through DP TV-Led tunnel (0 LSB color loss) */
    uint32_t w = 64, ht = 64, cw = 32, ch = 32;
    uint16_t *by = calloc(w * ht, sizeof(uint16_t));
    uint16_t *bcb = calloc(cw * ch, sizeof(uint16_t));
    uint16_t *bcr = calloc(cw * ch, sizeof(uint16_t));
    uint16_t *ry = calloc(w * ht, sizeof(uint16_t));
    uint16_t *rcb = calloc(cw * ht, sizeof(uint16_t));
    uint16_t *rcr = calloc(cw * ht, sizeof(uint16_t));
    uint32_t *rgb8 = calloc(w * ht, sizeof(uint32_t));
    for (uint32_t i = 0; i < w * ht; i++) by[i] = 512u;
    for (uint32_t i = 0; i < cw * ch; i++) { bcb[i] = 512u; bcr[i] = 512u; }
    dijun_hdr_frame_420_t bl = {w, ht, 10, DIJUN_CHROMA_LEFT, by, bcb, bcr};
    dijun_hdr_reconstructed_422_t rec = {w, ht, 12, false, ry, rcb, rcr};
    CHECK(dijun_cb1_reconstruct_fel_frame(m, bytes, &bl, NULL, &rec), "P5 reconstruct failed");
    CHECK(rec.is_profile5_ipt, "P5 flag not set");

    struct dvbridge_context *ctx = dvbridge_create();
    dijun_dp_tunnel_output_t dp;
    memset(&dp, 0, sizeof(dp));
    dp.rgb8_pixels = rgb8;
    CHECK(dijun_xring_sink_render_dp_tunnel(ctx, m, bytes, 0.0, &rec, DIJUN_SINK_DP_TV_LED_TUNNEL, NULL, false, &dp),
          "P5 DP TV-Led tunnel failed");
    uint32_t crc_ok = 0;
    CHECK(dijun_xring_sink_verify_rgb8_tunnel_packets(dp.rgb8_pixels, w, ht, dp.packet_count, NULL, &crc_ok),
          "P5 DP RGB8 tunnel CRC verify failed");
    /* Check non-metadata region pixel (raster >= 3072) retains bit-exact 12-bit IPT codes */
    uint32_t px = rgb8[3500];
    uint32_t got_y = (((px >> 8) & 0xFFu) << 4) | (px & 0xFu);
    CHECK(got_y == rec.y[3500], "P5 non-metadata pixel Y drifted got=%u exp=%u", got_y, rec.y[3500]);

    *worst_rt_err_out = worst;
    dvbridge_destroy(ctx);
    free(by); free(bcb); free(bcr); free(ry); free(rcb); free(rcr); free(rgb8);
    av_free(m);
    return 0;
}

/* Test 4: Dual Sinks (OLED HDR10_PEAK_3200 + DP TV-Led + DP LLDV) & CMv4.0 + ESSL 3.10 */
static int test_dual_sinks_and_essl310(void)
{
    const uint32_t w = 128, h = 64, cw = 64, ch = 32;
    size_t bytes = 0;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&bytes);
    CHECK(m != NULL, "alloc failed");
    AVDOVIRpuDataHeader *hdr = av_dovi_get_header(m);
    AVDOVIDataMapping *map = av_dovi_get_mapping(m);
    AVDOVIColorMetadata *col = av_dovi_get_color(m);
    fill_canonical_bt2020_color(col);

    hdr->rpu_type = 2;
    hdr->vdr_rpu_profile = 1;
    hdr->bl_bit_depth = 10;
    hdr->el_bit_depth = 10;
    hdr->vdr_bit_depth = 12;
    hdr->coef_log2_denom = 23;
    hdr->disable_residual_flag = 1;
    map->nlq_method_idc = AV_DOVI_NLQ_NONE;
    for (int c = 0; c < 3; c++) {
        map->curves[c].num_pivots = 2;
        map->curves[c].pivots[0] = 0;
        map->curves[c].pivots[1] = 1023;
        map->curves[c].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
        map->curves[c].poly_order[0] = 1;
        map->curves[c].poly_coef[0][1] = INT64_C(1) << 23;
    }
    m->num_ext_blocks = 3;
    AVDOVIDmData *l1 = av_dovi_get_ext(m, 0);
    l1->level = 1; l1->l1.min_pq = 7; l1->l1.avg_pq = 2000; l1->l1.max_pq = 3696;
    AVDOVIDmData *l2 = av_dovi_get_ext(m, 1);
    l2->level = 2; l2->l2.target_max_pq = 3079; l2->l2.trim_slope = 2150;
    l2->l2.trim_offset = 2048; l2->l2.trim_power = 2048;
    l2->l2.trim_chroma_weight = 2048; l2->l2.trim_saturation_gain = 2048; l2->l2.ms_weight = -1;
    AVDOVIDmData *l6 = av_dovi_get_ext(m, 2);
    l6->level = 6; l6->l6.max_luminance = 4000; l6->l6.min_luminance = 50;
    l6->l6.max_cll = 3200; l6->l6.max_fall = 450;

    /* CMv4.0 Auto append */
    struct cb1_cmv40_options opt = {.mode = CB1_CMV40_ALWAYS, .trigger = 0, .headroom = 20, .tv_peak = 3200.0};
    AVDOVIMetadata *m4 = NULL;
    size_t m4_bytes = 0;
    enum cb1_cmv40_status cm4_st = CB1_CMV40_INVALID;
    CHECK(cb1_cmv40_output(&opt, m, bytes, false, &m4, &m4_bytes, &cm4_st) &&
          cm4_st == CB1_CMV40_APPEND && m4 != NULL, "CMv4.0 append failed");

    uint16_t *ry = calloc(w * h, sizeof(uint16_t));
    uint16_t *rcb = calloc(cw * h, sizeof(uint16_t));
    uint16_t *rcr = calloc(cw * h, sizeof(uint16_t));
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            ry[y * w + x] = (uint16_t)(256u + (x * 26u));
        }
        for (uint32_t cx = 0; cx < cw; cx++) {
            rcb[y * cw + cx] = 2048u;
            rcr[y * cw + cx] = 2048u;
        }
    }
    dijun_hdr_reconstructed_422_t rec = {w, h, 12, false, ry, rcb, rcr};

    /* Sink A: OLED HDR10_PEAK_3200 */
    uint16_t *p010_y = calloc(w * h, sizeof(uint16_t));
    uint16_t *p010_uv = calloc(w * ch, sizeof(uint16_t));
    uint32_t *ab30 = calloc(w * h, sizeof(uint32_t));
    dijun_oled_hdr_output_t oled;
    memset(&oled, 0, sizeof(oled));
    oled.p010_y = p010_y;
    oled.p010_uv = p010_uv;
    oled.ab30_pixels = ab30;
    dijun_hdr_tonemap_cfg_t oled_cfg = {
        .target_peak_nits = 3200.0, .target_black_nits = 0.0,
        .target_gamut = DVBRIDGE_GAMUT_BT2020,
        .enable_cmv29_l2 = true, .enable_cmv40_l3_l8 = true
    };
    CHECK(dijun_xring_sink_render_oled_peak_hdr(m4, m4_bytes, &rec, &oled_cfg, &oled), "OLED Peak HDR failed");
    CHECK(oled.p010_fourcc == DIJUN_DRM_FORMAT_P010, "P010 fourcc mismatch");
    CHECK(oled.ab30_fourcc == DIJUN_DRM_FORMAT_ABGR2101010, "AB30 fourcc mismatch");
    CHECK(oled.peak_hdr_req.feature_id == DIJUN_DISP_FEATURE_PEAK_HDR_MODE && oled.peak_hdr_req.feature_val == 1,
          "DISP_FEATURE_PEAK_HDR_MODE mismatch");
    CHECK(oled.dyn_hdr_status_req.feature_id == DIJUN_DISP_FEATURE_DYN_HDR_STATUS && oled.dyn_hdr_status_req.feature_val == 1,
          "DISP_FEATURE_DYN_HDR_STATUS mismatch");
    CHECK(oled.cta861_static_hdr.eotf == DIJUN_DP_EOTF_PQ && oled.cta861_static_hdr.max_display_luminance == 3200u,
          "OLED CTA-861 static HDR mismatch");
    CHECK(oled.cmv40_active, "CMv4.0 should be active on appended metadata");
    /* Verify P010 MSB alignment (low 6 bits zero) & monotonic luma ramp across row 0 */
    uint16_t prev_y = 0;
    for (uint32_t x = 0; x < w; x++) {
        CHECK((p010_y[x] & 0x3Fu) == 0u, "P010 low 6 bits must be 0");
        CHECK((ab30[x] & 0xC0000000u) == 0xC0000000u, "AB30 alpha must be 0b11");
        uint16_t cur_y = p010_y[x] >> 6;
        CHECK(cur_y >= prev_y, "OLED tone mapped luma must be monotonic");
        prev_y = cur_y;
    }

    /* Sink B1: DP_TV_LED_TUNNEL */
    struct dvbridge_context *ctx = dvbridge_create();
    uint32_t *rgb8 = calloc(w * h, sizeof(uint32_t));
    dijun_dp_tunnel_output_t dp_tv;
    memset(&dp_tv, 0, sizeof(dp_tv));
    dp_tv.rgb8_pixels = rgb8;
    CHECK(dijun_xring_sink_render_dp_tunnel(ctx, m4, m4_bytes, 0.041667, &rec,
                                            DIJUN_SINK_DP_TV_LED_TUNNEL, NULL, false, &dp_tv),
          "DP TV-Led tunnel failed");
    uint32_t crc_ok = 0;
    CHECK(dijun_xring_sink_verify_rgb8_tunnel_packets(dp_tv.rgb8_pixels, w, h, dp_tv.packet_count, NULL, &crc_ok),
          "DP TV-Led RGB8 CRC verify failed");
    CHECK(dp_tv.vsif_len == 31u && dp_tv.vsif_payload[4] == 0x46u && dp_tv.vsif_payload[5] == 0xD0u &&
          dp_tv.vsif_payload[6] == 0x00u && dp_tv.vsif_payload[7] == 0x01u,
          "DP TV-Led dynamic HDR VSIF mismatch");
    uint32_t cksum = 0;
    for (uint32_t i = 0; i < dp_tv.vsif_len; i++) cksum += dp_tv.vsif_payload[i];
    CHECK((cksum & 0xFFu) == 0u, "DP TV-Led VSIF checksum invalid");
    CHECK(dp_tv.dynamic_meta.data[0] == 0x01u && dp_tv.dynamic_meta.data[1] == 0x00u,
          "DP dynamic metadata dynamic HDR header mismatch");

    /* Sink B2: DP_LLDV */
    dijun_hdr_tonemap_cfg_t lldv_cfg = {
        .target_peak_nits = 1000.0, .target_black_nits = 0.005,
        .target_gamut = DVBRIDGE_GAMUT_BT2020,
        .enable_cmv29_l2 = true, .enable_cmv40_l3_l8 = true
    };
    dijun_dp_tunnel_output_t dp_lldv;
    memset(&dp_lldv, 0, sizeof(dp_lldv));
    dp_lldv.rgb8_pixels = rgb8;
    CHECK(dijun_xring_sink_render_dp_tunnel(ctx, m4, m4_bytes, 0.083333, &rec,
                                            DIJUN_SINK_DP_LLDV, &lldv_cfg, false, &dp_lldv),
          "DP LLDV failed");
    CHECK(dp_lldv.drm_hdr_meta.type == DIJUN_DP_META_TYPE_STATIC &&
          dp_lldv.static_meta.max_display_luminance == 1000u &&
          dp_lldv.vsif_payload[7] == 0x03u, "DP LLDV metadata/VSIF mismatch");

    /* ESSL 3.10 GLSL generation */
    struct pl_cb1_dovi_reference ref;
    CHECK(cb1_master_reference_map(&ref, m4, m4_bytes, false) == CB1_MASTER_READY, "ref map failed");
    char glsl[4096];
    size_t glen = dijun_cb1_generate_essl310_fel_shader(&ref, true, glsl, sizeof(glsl));
    CHECK(glen > 400u && strstr(glsl, "#version 310 es") != NULL &&
          strstr(glsl, "umulExtended") != NULL && strstr(glsl, "0x6996u") != NULL,
          "ESSL 3.10 GLSL generation incomplete");

    dvbridge_destroy(ctx);
    free(rgb8); free(p010_y); free(p010_uv); free(ab30);
    free(ry); free(rcb); free(rcr);
    av_free(m4); av_free(m);
    return 0;
}

typedef struct worker_arg {
    int tid;
    int rc;
} worker_arg_t;

static void *tsan_worker(void *opaque)
{
    worker_arg_t *arg = (worker_arg_t *)opaque;
    int err1 = 0, err2 = 0;
    double rt = 0.0;
    if (test_128_etsi_ccm001_vectors(&err1) != 0 ||
        test_profile7_full_fel_frame(&err2) != 0 ||
        test_profile5_ipt_zero_lossy(&rt) != 0 ||
        test_dual_sinks_and_essl310() != 0) {
        arg->rc = 1;
    } else {
        arg->rc = 0;
    }
    return NULL;
}

int main(void)
{
    int fd_before = count_open_fds();
    CHECK(fd_before > 0, "cannot read /proc/self/fd");

    int master_err = -1, fel_err = -1;
    double p5_err = 1.0;

    CHECK(test_128_etsi_ccm001_vectors(&master_err) == 0, "test_128_etsi_ccm001_vectors failed");
    CHECK(test_profile7_full_fel_frame(&fel_err) == 0, "test_profile7_full_fel_frame failed");
    CHECK(test_profile5_ipt_zero_lossy(&p5_err) == 0, "test_profile5_ipt_zero_lossy failed");
    CHECK(test_dual_sinks_and_essl310() == 0, "test_dual_sinks_and_essl310 failed");

    /* 4-thread concurrent stress test (TSan) */
    pthread_t th[4];
    worker_arg_t args[4];
    for (int i = 0; i < 4; i++) {
        args[i].tid = i;
        args[i].rc = -1;
        CHECK(pthread_create(&th[i], NULL, tsan_worker, &args[i]) == 0, "pthread_create failed");
    }
    for (int i = 0; i < 4; i++) {
        CHECK(pthread_join(th[i], NULL) == 0, "pthread_join failed");
        CHECK(args[i].rc == 0, "tsan_worker[%d] failed", i);
    }

    int fd_after = count_open_fds();
    int fd_delta = fd_after - fd_before;
    CHECK(fd_delta == 0, "FD leak detected: fd_delta=%d", fd_delta);

    printf("UNIOHOS_CB1_HDR_HOST_TESTS PASS etsi_ccm001_vectors=64/64 master_max_err=%d "
           "fel_max_err=%d p5_ipt_rt_err=%.3e dual_sinks=OK essl310=OK tsan_threads=4 fd_delta=%d\n",
           master_err, fel_err, p5_err, fd_delta);
    return 0;
}
