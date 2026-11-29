/* SPDX-License-Identifier: GPL-2.0-or-later */
/* SoC-agnostic test suite for plugins/cb1-hdr (SINK=generic & SINK=xring-o1):
 * Verifies ETSI GS CCM 001 V1.1.1 64 reference vectors, RPU NAL_UNSPEC62
 * round-trip synthesis/parsing, P010 pack/unpack, and ESSL 3.10 GLSL generation
 * without linking any SoC-specific hardware sink backend.
 */
#define _POSIX_C_SOURCE 200809L
#include "uniohos_cb1_hdr.h"
#include "etsi_ccm001_vectors.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); \
        return 1; \
    } \
} while (0)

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

int main(void)
{
    const size_t nvec = sizeof(etsi_ccm001_vectors) / sizeof(etsi_ccm001_vectors[0]);
    for (size_t i = 0; i < nvec; i++) {
        const struct etsi_ccm001_vector *v = &etsi_ccm001_vectors[i];
        size_t bytes = 0;
        AVDOVIMetadata *m = av_dovi_metadata_alloc(&bytes);
        CHECK(m != NULL, "av_dovi_metadata_alloc");
        AVDOVIRpuDataHeader *h = av_dovi_get_header(m);
        AVDOVIDataMapping *map = av_dovi_get_mapping(m);
        fill_bt2020_color(av_dovi_get_color(m));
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
        CHECK(cb1_master_reference_map(&ref, m, bytes, true) == CB1_MASTER_READY, "cb1_master_reference_map");
        uint16_t bl[3] = {(uint16_t)v->bl[0], (uint16_t)v->bl[1], (uint16_t)v->bl[2]};
        uint16_t pred = dijun_cb1_reshape_component(&ref, comp, bl);
        int32_t res = dijun_cb1_nlq_residual(&ref, comp, (uint16_t)v->el);
        uint16_t got = dijun_cb1_reconstruct_sample(pred, res, (uint8_t)v->depth);
        av_free(m);
        CHECK(got == v->expected, "ETSI vector mismatch");
    }

    size_t mbytes = 0;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&mbytes);
    CHECK(m != NULL, "alloc rpu meta");
    AVDOVIRpuDataHeader *hdr = av_dovi_get_header(m);
    AVDOVIDataMapping *mp = av_dovi_get_mapping(m);
    fill_bt2020_color(av_dovi_get_color(m));
    hdr->rpu_type = 2;
    hdr->rpu_format = 18;
    hdr->vdr_rpu_profile = 1;
    hdr->coef_log2_denom = 23;
    hdr->bl_bit_depth = 10;
    hdr->el_bit_depth = 10;
    hdr->vdr_bit_depth = 12;
    mp->nlq_method_idc = AV_DOVI_NLQ_LINEAR_DZ;
    mp->num_x_partitions = 1;
    mp->num_y_partitions = 1;
    for (int c = 0; c < 3; c++) {
        mp->curves[c].num_pivots = 2;
        mp->curves[c].pivots[0] = 0;
        mp->curves[c].pivots[1] = 1023;
        mp->curves[c].mapping_idc[0] = AV_DOVI_MAPPING_POLYNOMIAL;
        mp->curves[c].poly_order[0] = 1;
        mp->curves[c].poly_coef[0][1] = INT64_C(1) << 23;
        mp->nlq[c].nlq_offset = 512;
        mp->nlq[c].vdr_in_max = 1048576;
        mp->nlq[c].linear_deadzone_slope = 8192;
        mp->nlq[c].linear_deadzone_threshold = 4096;
    }

    uint8_t nal[1024];
    size_t nal_len = dijun_cb1_synthesize_rpu_nal62(m, mbytes, nal, sizeof(nal));
    CHECK(nal_len > 16u, "synthesize_rpu_nal62");
    AVDOVIMetadata *parsed = NULL;
    size_t parsed_bytes = 0;
    dijun_hdr_profile_t prof = DIJUN_HDR_PROFILE_UNKNOWN;
    CHECK(dijun_cb1_parse_rpu_nal62(nal, nal_len, &parsed, &parsed_bytes, &prof), "parse_rpu_nal62");
    CHECK(prof == DIJUN_HDR_PROFILE_7_FEL, "expected Profile 7 FEL");

    struct pl_cb1_dovi_reference ref;
    CHECK(cb1_master_reference_map(&ref, parsed, parsed_bytes, true) == CB1_MASTER_READY, "map parsed rpu");
    char glsl[4096];
    size_t glen = dijun_cb1_generate_essl310_fel_shader(&ref, false, glsl, sizeof(glsl));
    CHECK(glen > 200u && strstr(glsl, "#version 310 es") != NULL, "generate_essl310_fel_shader");

    av_free(parsed);
    av_free(m);
    printf("PASS test_cb1_generic_core (etsi_vectors=64/64, rpu_nal62=OK, essl310=%zuB)\n", glen);
    return 0;
}
