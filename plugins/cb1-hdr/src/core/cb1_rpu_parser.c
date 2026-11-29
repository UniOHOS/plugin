/* SPDX-License-Identifier: GPL-2.0-or-later */
/* dijun XRING O1 Native Zero-FFmpeg NAL_UNSPEC62 (ETSI GS CCM 001 dynamic HDR RPU) Parser,
 * Bitstream Synthesizer, and Dual-VC8000D BL+EL+RPU PTS Synchronizer.
 *
 * Supports:
 *   - Profile 5 (IPT-PQ-C2 single-layer full-range)
 *   - Profile 7 (10-bit MEL & 12-bit Full FEL with LINEAR_DZ NLQ + half/full EL)
 *   - Profile 8.1 (HDR10 PQ cross-compatible)
 *   - Profile 8.4 (HLG ARIB STD-B67 cross-compatible, ext_mapping_idc_0_4 == 4)
 *   - CMv2.9 (L1, L2, L5, L6) + CMv4.0 (L3, L4, L8, L9, L10, L11, L254)
 *     with exact dvbridge_raw_magic ("ABDV" = 0x41424456) wire preservation.
 *
 * Strictly zero abort(), zero assert(), zero exit()/_exit(), zero fchmod(), zero emutls.
 */
#include "uniohos_cb1_hdr.h"
#include "dvbridge_metadata_bounds.h"

#include <libavutil/bswap.h>
#include <libavutil/crc.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define DVBRIDGE_RAW_MAGIC_ABDV 0x41424456u
#define DIJUN_RPU_MAX_RBSP      2048u

typedef struct rpu_bitreader {
    const uint8_t *buf;
    size_t bit_len;
    size_t bit_pos;
    bool   overflow;
} rpu_bitreader_t;

static inline uint64_t br_get_bits(rpu_bitreader_t *br, unsigned n)
{
    if (n == 0u) return 0ULL;
    if (n > 64u || br->bit_pos + n > br->bit_len) {
        br->overflow = true;
        return 0ULL;
    }
    uint64_t val = 0ULL;
    for (unsigned i = 0; i < n; i++) {
        size_t p = br->bit_pos++;
        uint8_t bit = (br->buf[p >> 3] >> (7u - (p & 7u))) & 1u;
        val = (val << 1) | bit;
    }
    return val;
}

static inline int64_t br_get_sbits(rpu_bitreader_t *br, unsigned n)
{
    if (n == 0u || n > 63u) return 0;
    uint64_t u = br_get_bits(br, n);
    uint64_t sign_bit = 1ULL << (n - 1u);
    if (u & sign_bit) {
        return (int64_t)(u - (1ULL << n));
    }
    return (int64_t)u;
}

static uint64_t br_get_ue(rpu_bitreader_t *br)
{
    unsigned zeros = 0u;
    while (!br->overflow) {
        if (br->bit_pos >= br->bit_len) {
            br->overflow = true;
            return 0ULL;
        }
        uint64_t b = br_get_bits(br, 1u);
        if (b != 0ULL) break;
        zeros++;
        if (zeros > 31u) {
            br->overflow = true;
            return 0ULL;
        }
    }
    if (zeros == 0u) return 0ULL;
    uint64_t suffix = br_get_bits(br, zeros);
    return ((1ULL << zeros) - 1ULL) + suffix;
}

static int64_t br_get_se(rpu_bitreader_t *br)
{
    uint64_t code = br_get_ue(br);
    if (code == 0ULL) return 0;
    int64_t mag = (int64_t)((code + 1ULL) >> 1);
    return (code & 1ULL) ? mag : -mag;
}

static inline void br_align_byte(rpu_bitreader_t *br)
{
    while ((br->bit_pos & 7u) != 0u && !br->overflow) {
        (void)br_get_bits(br, 1u);
    }
}

typedef struct rpu_bitwriter {
    uint8_t *buf;
    size_t   byte_cap;
    size_t   bit_pos;
    bool     overflow;
} rpu_bitwriter_t;

static inline void bw_put_bits(rpu_bitwriter_t *bw, unsigned n, uint64_t val)
{
    if (n == 0u) return;
    if (n > 64u || ((bw->bit_pos + n + 7u) >> 3) > bw->byte_cap) {
        bw->overflow = true;
        return;
    }
    for (unsigned i = 0; i < n; i++) {
        unsigned shift = n - 1u - i;
        uint8_t bit = (uint8_t)((val >> shift) & 1ULL);
        size_t p = bw->bit_pos++;
        if ((p & 7u) == 0u) bw->buf[p >> 3] = 0u;
        bw->buf[p >> 3] |= (uint8_t)(bit << (7u - (p & 7u)));
    }
}

static inline void bw_put_sbits(rpu_bitwriter_t *bw, unsigned n, int64_t val)
{
    uint64_t mask = (n >= 64u) ? UINT64_MAX : ((1ULL << n) - 1ULL);
    bw_put_bits(bw, n, (uint64_t)val & mask);
}

static void bw_put_ue(rpu_bitwriter_t *bw, uint64_t val)
{
    uint64_t code = val + 1ULL;
    unsigned bits = 0u;
    uint64_t tmp = code;
    while (tmp > 0ULL) {
        bits++;
        tmp >>= 1;
    }
    if (bits == 0u || bits > 32u) {
        bw->overflow = true;
        return;
    }
    unsigned zeros = bits - 1u;
    bw_put_bits(bw, zeros, 0ULL);
    bw_put_bits(bw, bits, code);
}

static void bw_put_se(rpu_bitwriter_t *bw, int64_t val)
{
    uint64_t code = 0ULL;
    if (val > 0) {
        code = ((uint64_t)val << 1) - 1ULL;
    } else if (val < 0) {
        uint64_t mag = (uint64_t)(-(val + 1)) + 1ULL;
        code = mag << 1;
    }
    bw_put_ue(bw, code);
}

static inline void bw_align_zero(rpu_bitwriter_t *bw)
{
    while ((bw->bit_pos & 7u) != 0u && !bw->overflow) {
        bw_put_bits(bw, 1u, 0ULL);
    }
}

static uint32_t rpu_crc32_ieee_msb(const uint8_t *data, size_t len)
{
    const AVCRC *tbl = av_crc_get_table(AV_CRC_32_IEEE);
    if (!tbl) return 0xFFFFFFFFu;
    return av_bswap32(av_crc(tbl, UINT32_MAX, data, len));
}

static uint64_t gcd_u64(uint64_t a, uint64_t b)
{
    while (b != 0ULL) {
        uint64_t t = a % b;
        a = b;
        b = t;
    }
    return a ? a : 1ULL;
}

static AVRational make_offset_q28(uint32_t raw)
{
    if (raw == 0u) return (AVRational){0, 1};
    uint64_t g = gcd_u64((uint64_t)raw, 1ULL << 28);
    return (AVRational){(int)((uint64_t)raw / g), (int)((1ULL << 28) / g)};
}

static uint32_t encode_offset_q28(AVRational q)
{
    if (q.den <= 0 || q.num <= 0) return 0u;
    int64_t v = ((int64_t)q.num * (1LL << 28) + (q.den / 2)) / q.den;
    if (v < 0) return 0u;
    if (v > (int64_t)UINT32_MAX) return UINT32_MAX;
    return (uint32_t)v;
}

dijun_hdr_profile_t dijun_cb1_detect_profile(const AVDOVIMetadata *metadata,
                                              size_t metadata_bytes)
{
    if (!metadata || !dvbridge_metadata_bounds(metadata, metadata_bytes)) {
        return DIJUN_HDR_PROFILE_UNKNOWN;
    }
    const AVDOVIRpuDataHeader *h = av_dovi_get_header(metadata);
    const AVDOVIColorMetadata *c = av_dovi_get_color(metadata);
    if (h->vdr_rpu_profile == 0u && (h->bl_video_full_range_flag != 0u || c->signal_color_space == 2u)) {
        return DIJUN_HDR_PROFILE_5;
    }
    if (h->vdr_rpu_profile == 1u) {
        return (h->disable_residual_flag == 0u) ? DIJUN_HDR_PROFILE_7_FEL : DIJUN_HDR_PROFILE_7_MEL;
    }
    if (h->vdr_rpu_profile == 2u) {
        if (h->ext_mapping_idc_0_4 == 4u) {
            return DIJUN_HDR_PROFILE_8_4;
        }
        return DIJUN_HDR_PROFILE_8_1;
    }
    return DIJUN_HDR_PROFILE_UNKNOWN;
}

/* Strip Annex-B start code + optional 2-byte HEVC NAL_UNSPEC62 header + remove 0x00 0x00 0x03 */
static bool extract_rpu_rbsp(const uint8_t *nal, size_t nal_len,
                             uint8_t *rbsp_out, size_t rbsp_cap, size_t *out_rbsp_len)
{
    if (!nal || nal_len < 6u || !rbsp_out || !out_rbsp_len) return false;
    size_t pos = 0u;
    if (nal_len >= 4u && nal[0] == 0u && nal[1] == 0u && nal[2] == 0u && nal[3] == 1u) {
        pos = 4u;
    } else if (nal_len >= 3u && nal[0] == 0u && nal[1] == 0u && nal[2] == 1u) {
        pos = 3u;
    }
    if (pos >= nal_len) return false;

    /* Check optional 2-byte HEVC NAL header: nal_unit_type = (b0 >> 1) & 0x3F == 62 (0x7C / 0x7D) */
    if (pos + 2u < nal_len && (((nal[pos] >> 1) & 0x3Fu) == 62u)) {
        pos += 2u;
    }

    size_t out_n = 0u;
    unsigned zero_run = 0u;
    for (size_t i = pos; i < nal_len; i++) {
        uint8_t b = nal[i];
        if (zero_run >= 2u && b == 0x03u) {
            if (i + 1u >= nal_len || nal[i + 1u] > 0x03u) {
                return false; /* Malformed emulation prevention sequence */
            }
            zero_run = 0u;
            continue;
        }
        if (out_n >= rbsp_cap) return false;
        rbsp_out[out_n++] = b;
        if (b == 0x00u) {
            zero_run++;
        } else {
            zero_run = 0u;
        }
    }
    /* Trim trailing zero bytes after RBSP stop byte 0x80 */
    while (out_n > 1u && rbsp_out[out_n - 1u] == 0x00u) {
        out_n--;
    }
    if (out_n < 7u || rbsp_out[0] != 0x19u) {
        return false;
    }
    *out_rbsp_len = out_n;
    return true;
}

static bool parse_ext_block(AVDOVIDmData *ext, uint8_t level, const uint8_t *raw, size_t len)
{
    memset(ext, 0, sizeof(*ext));
    ext->level = level;
    if (len <= sizeof(ext->dvbridge_original_bytes)) {
        ext->dvbridge_raw_magic = DVBRIDGE_RAW_MAGIC_ABDV;
        ext->dvbridge_original_length = (uint32_t)len;
        if (len > 0u) memcpy(ext->dvbridge_original_bytes, raw, len);
    }

    rpu_bitreader_t br = { .buf = raw, .bit_len = len * 8u, .bit_pos = 0u, .overflow = false };
    switch (level) {
    case 1:
        if (len != 5u) return false;
        ext->l1.min_pq = (uint16_t)br_get_bits(&br, 12u);
        ext->l1.max_pq = (uint16_t)br_get_bits(&br, 12u);
        ext->l1.avg_pq = (uint16_t)br_get_bits(&br, 12u);
        break;
    case 2:
        if (len != 11u) return false;
        ext->l2.target_max_pq        = (uint16_t)br_get_bits(&br, 12u);
        ext->l2.trim_slope           = (uint16_t)br_get_bits(&br, 12u);
        ext->l2.trim_offset          = (uint16_t)br_get_bits(&br, 12u);
        ext->l2.trim_power           = (uint16_t)br_get_bits(&br, 12u);
        ext->l2.trim_chroma_weight   = (uint16_t)br_get_bits(&br, 12u);
        ext->l2.trim_saturation_gain = (uint16_t)br_get_bits(&br, 12u);
        ext->l2.ms_weight            = (int16_t)br_get_sbits(&br, 13u);
        break;
    case 3:
        if (len != 5u) return false;
        ext->l3.min_pq_offset = (uint16_t)br_get_bits(&br, 12u);
        ext->l3.max_pq_offset = (uint16_t)br_get_bits(&br, 12u);
        ext->l3.avg_pq_offset = (uint16_t)br_get_bits(&br, 12u);
        break;
    case 4:
        if (len != 3u) return false;
        ext->l4.anchor_pq    = (uint16_t)br_get_bits(&br, 12u);
        ext->l4.anchor_power = (uint16_t)br_get_bits(&br, 12u);
        break;
    case 5:
        if (len != 7u) return false;
        ext->l5.left_offset   = (uint16_t)br_get_bits(&br, 13u);
        ext->l5.right_offset  = (uint16_t)br_get_bits(&br, 13u);
        ext->l5.top_offset    = (uint16_t)br_get_bits(&br, 13u);
        ext->l5.bottom_offset = (uint16_t)br_get_bits(&br, 13u);
        break;
    case 6:
        if (len != 8u) return false;
        ext->l6.max_luminance = (uint16_t)br_get_bits(&br, 16u);
        ext->l6.min_luminance = (uint16_t)br_get_bits(&br, 16u);
        ext->l6.max_cll       = (uint16_t)br_get_bits(&br, 16u);
        ext->l6.max_fall      = (uint16_t)br_get_bits(&br, 16u);
        break;
    case 8:
        if (len != 10u && len != 12u && len != 13u && len != 19u && len != 25u) return false;
        ext->l8.target_display_index = (uint8_t)br_get_bits(&br, 8u);
        ext->l8.trim_slope           = (uint16_t)br_get_bits(&br, 12u);
        ext->l8.trim_offset          = (uint16_t)br_get_bits(&br, 12u);
        ext->l8.trim_power           = (uint16_t)br_get_bits(&br, 12u);
        ext->l8.trim_chroma_weight   = (uint16_t)br_get_bits(&br, 12u);
        ext->l8.trim_saturation_gain = (uint16_t)br_get_bits(&br, 12u);
        ext->l8.ms_weight            = (uint16_t)br_get_bits(&br, 12u);
        if (len >= 12u) ext->l8.target_mid_contrast = (uint16_t)br_get_bits(&br, 12u);
        if (len >= 13u) ext->l8.clip_trim = (uint16_t)br_get_bits(&br, 12u);
        if (len >= 19u) {
            for (int i = 0; i < 6; i++) ext->l8.saturation_vector_field[i] = (uint8_t)br_get_bits(&br, 8u);
        }
        if (len >= 25u) {
            for (int i = 0; i < 6; i++) ext->l8.hue_vector_field[i] = (uint8_t)br_get_bits(&br, 8u);
        }
        break;
    case 9:
        if (len != 1u && len != 17u) return false;
        ext->l9.source_primary_index = (uint8_t)br_get_bits(&br, 8u);
        break;
    case 10:
        if (len != 5u && len != 21u) return false;
        ext->l10.target_display_index = (uint8_t)br_get_bits(&br, 8u);
        ext->l10.target_max_pq        = (uint16_t)br_get_bits(&br, 12u);
        ext->l10.target_min_pq        = (uint16_t)br_get_bits(&br, 12u);
        ext->l10.target_primary_index = (uint8_t)br_get_bits(&br, 8u);
        break;
    case 11:
        if (len != 4u) return false;
        ext->l11.content_type        = (uint8_t)(raw[0] & 0x0Fu);
        ext->l11.whitepoint          = (uint8_t)((raw[1] >> 4) & 0x0Fu);
        ext->l11.reference_mode_flag = (uint8_t)((raw[1] >> 3) & 0x01u);
        break;
    case 254:
        if (len != 2u) return false;
        ext->l254.dm_mode          = raw[0];
        ext->l254.dm_version_index = raw[1];
        break;
    default:
        break;
    }
    return !br.overflow;
}

bool dijun_cb1_parse_rpu_nal62(const uint8_t *nal_buf,
                               size_t nal_len,
                               AVDOVIMetadata **out_metadata,
                               size_t *out_metadata_bytes,
                               dijun_hdr_profile_t *out_profile)
{
    if (out_metadata) *out_metadata = NULL;
    if (out_metadata_bytes) *out_metadata_bytes = 0u;
    if (out_profile) *out_profile = DIJUN_HDR_PROFILE_UNKNOWN;
    if (!nal_buf || !out_metadata || !out_metadata_bytes) return false;

    uint8_t rbsp[DIJUN_RPU_MAX_RBSP];
    size_t rbsp_len = 0u;
    if (!extract_rpu_rbsp(nal_buf, nal_len, rbsp, sizeof(rbsp), &rbsp_len)) {
        return false;
    }

    /* Verify trailing stop byte (0x80) and 32-bit IEEE CRC32 over payload rbsp[1 .. rbsp_len-6] */
    if (rbsp_len < 7u || rbsp[rbsp_len - 1u] != 0x80u) {
        return false;
    }
    size_t crc_pos = rbsp_len - 5u;
    uint32_t expected_crc = ((uint32_t)rbsp[crc_pos] << 24) |
                            ((uint32_t)rbsp[crc_pos + 1u] << 16) |
                            ((uint32_t)rbsp[crc_pos + 2u] << 8) |
                            (uint32_t)rbsp[crc_pos + 3u];
    uint32_t computed_crc = rpu_crc32_ieee_msb(rbsp + 1u, crc_pos - 1u);
    if (computed_crc != expected_crc) {
        return false;
    }

    size_t meta_sz = 0u;
    AVDOVIMetadata *m = av_dovi_metadata_alloc(&meta_sz);
    if (!m) return false;

    AVDOVIRpuDataHeader *hdr = av_dovi_get_header(m);
    AVDOVIDataMapping   *map = av_dovi_get_mapping(m);
    AVDOVIColorMetadata *col = av_dovi_get_color(m);

    rpu_bitreader_t br = {
        .buf = rbsp + 1u,
        .bit_len = (crc_pos - 1u) * 8u,
        .bit_pos = 0u,
        .overflow = false
    };

    hdr->rpu_type = (uint8_t)br_get_bits(&br, 6u);
    hdr->rpu_format = (uint16_t)br_get_bits(&br, 11u);
    if (hdr->rpu_type != 2u) {
        av_free(m);
        return false;
    }

    hdr->vdr_rpu_profile = (uint8_t)br_get_bits(&br, 4u);
    hdr->vdr_rpu_level   = (uint8_t)br_get_bits(&br, 4u);
    uint8_t seq_present  = (uint8_t)br_get_bits(&br, 1u);
    if (seq_present) {
        hdr->chroma_resampling_explicit_filter_flag = (uint8_t)br_get_bits(&br, 1u);
        hdr->coef_data_type = (uint8_t)br_get_bits(&br, 2u);
        if (hdr->coef_data_type == 0u) {
            uint64_t denom = br_get_ue(&br);
            if (denom > 23u) { av_free(m); return false; }
            hdr->coef_log2_denom = (uint8_t)denom;
        } else {
            av_free(m);
            return false;
        }
        hdr->vdr_rpu_normalized_idc = (uint8_t)br_get_bits(&br, 2u);
        hdr->bl_video_full_range_flag = (uint8_t)br_get_bits(&br, 1u);
        if ((hdr->rpu_format & 0x700u) == 0u) {
            uint64_t bl_m8 = br_get_ue(&br);
            uint64_t el_raw = br_get_ue(&br);
            uint64_t vdr_m8 = br_get_ue(&br);
            uint64_t el_m8 = el_raw & 0xFu;
            uint64_t ext_map = el_raw >> 4u;
            if (bl_m8 > 8u || el_m8 > 8u || vdr_m8 > 8u) { av_free(m); return false; }
            hdr->bl_bit_depth = (uint8_t)(bl_m8 + 8u);
            hdr->el_bit_depth = (uint8_t)(el_m8 + 8u);
            hdr->ext_mapping_idc_0_4 = (uint8_t)(ext_map & 0x1Fu);
            hdr->ext_mapping_idc_5_7 = (uint8_t)((ext_map >> 5u) & 0x07u);
            hdr->vdr_bit_depth = (uint8_t)(vdr_m8 + 8u);
            hdr->spatial_resampling_filter_flag = (uint8_t)br_get_bits(&br, 1u);
            (void)br_get_bits(&br, 3u); /* reserved_zero_3bits */
            hdr->el_spatial_resampling_filter_flag = (uint8_t)br_get_bits(&br, 1u);
            hdr->disable_residual_flag = (uint8_t)br_get_bits(&br, 1u);
        }
    }

    uint8_t dm_present = (uint8_t)br_get_bits(&br, 1u);
    uint8_t use_prev_vdr = (uint8_t)br_get_bits(&br, 1u);
    uint64_t vdr_id = br_get_ue(&br);
    if (use_prev_vdr || vdr_id > 255u) {
        av_free(m);
        return false;
    }
    map->vdr_rpu_id = (uint8_t)vdr_id;
    map->mapping_color_space = (uint8_t)br_get_ue(&br);
    map->mapping_chroma_format_idc = (uint8_t)br_get_ue(&br);
    map->num_x_partitions = 1u;
    map->num_y_partitions = 1u;

    const unsigned denom = hdr->coef_log2_denom;
    for (int c = 0; c < 3; c++) {
        AVDOVIReshapingCurve *cv = &map->curves[c];
        uint64_t np_m2 = br_get_ue(&br);
        if (np_m2 > (AV_DOVI_MAX_PIECES - 1)) { av_free(m); return false; }
        cv->num_pivots = (uint8_t)(np_m2 + 2u);
        uint16_t acc = 0u;
        for (uint8_t i = 0u; i < cv->num_pivots; i++) {
            uint16_t delta = (uint16_t)br_get_bits(&br, hdr->bl_bit_depth);
            acc = (uint16_t)(acc + delta);
            cv->pivots[i] = acc;
        }
    }

    if (!hdr->disable_residual_flag) {
        uint8_t nlq_idc = (uint8_t)br_get_bits(&br, 3u);
        uint8_t nlq_np_m2 = (uint8_t)br_get_bits(&br, 1u);
        if (nlq_idc != 0u || nlq_np_m2 != 0u) { av_free(m); return false; }
        map->nlq_method_idc = AV_DOVI_NLQ_LINEAR_DZ;
        map->nlq_pivots[0] = 0u;
        map->nlq_pivots[1] = (uint16_t)((1u << hdr->bl_bit_depth) - 1u);
    } else {
        map->nlq_method_idc = AV_DOVI_NLQ_NONE;
    }

    uint64_t num_x_m1 = br_get_ue(&br);
    uint64_t num_y_m1 = br_get_ue(&br);
    map->num_x_partitions = (uint32_t)(num_x_m1 + 1u);
    map->num_y_partitions = (uint32_t)(num_y_m1 + 1u);
    if (map->num_x_partitions != 1u || map->num_y_partitions != 1u) {
        av_free(m);
        return false;
    }

    for (int c = 0; c < 3; c++) {
        AVDOVIReshapingCurve *cv = &map->curves[c];
        for (uint8_t p = 0u; p + 1u < cv->num_pivots; p++) {
            uint64_t midc = br_get_ue(&br);
            if (midc == AV_DOVI_MAPPING_POLYNOMIAL) {
                cv->mapping_idc[p] = AV_DOVI_MAPPING_POLYNOMIAL;
                uint64_t ord_m1 = br_get_ue(&br);
                if (ord_m1 > 1u) { av_free(m); return false; }
                cv->poly_order[p] = (uint8_t)(ord_m1 + 1u);
                uint8_t lin_interp = (uint8_t)br_get_bits(&br, 1u);
                if (lin_interp) { av_free(m); return false; }
                for (uint8_t k = 0u; k <= cv->poly_order[p]; k++) {
                    int64_t ip = br_get_se(&br);
                    uint64_t fp = br_get_bits(&br, denom);
                    cv->poly_coef[p][k] = (ip * ((int64_t)1 << denom)) + (int64_t)fp;
                }
            } else if (midc == AV_DOVI_MAPPING_MMR) {
                cv->mapping_idc[p] = AV_DOVI_MAPPING_MMR;
                uint8_t ord_m1 = (uint8_t)br_get_bits(&br, 2u);
                if (ord_m1 > 2u) { av_free(m); return false; }
                cv->mmr_order[p] = (uint8_t)(ord_m1 + 1u);
                int64_t cip = br_get_se(&br);
                uint64_t cfp = br_get_bits(&br, denom);
                cv->mmr_constant[p] = (cip * ((int64_t)1 << denom)) + (int64_t)cfp;
                for (uint8_t o = 0u; o < cv->mmr_order[p]; o++) {
                    for (int t = 0; t < 7; t++) {
                        int64_t mip = br_get_se(&br);
                        uint64_t mfp = br_get_bits(&br, denom);
                        cv->mmr_coef[p][o][t] = (mip * ((int64_t)1 << denom)) + (int64_t)mfp;
                    }
                }
            } else {
                av_free(m);
                return false;
            }
        }
    }

    if (!hdr->disable_residual_flag) {
        for (int c = 0; c < 3; c++) {
            AVDOVINLQParams *nq = &map->nlq[c];
            nq->nlq_offset = (uint16_t)br_get_bits(&br, hdr->el_bit_depth);
            uint64_t vim_i = br_get_ue(&br);
            uint64_t vim_f = br_get_bits(&br, denom);
            nq->vdr_in_max = (vim_i << denom) | vim_f;
            uint64_t dzs_i = br_get_ue(&br);
            uint64_t dzs_f = br_get_bits(&br, denom);
            nq->linear_deadzone_slope = (dzs_i << denom) | dzs_f;
            uint64_t dzt_i = br_get_ue(&br);
            uint64_t dzt_f = br_get_bits(&br, denom);
            nq->linear_deadzone_threshold = (dzt_i << denom) | dzt_f;
        }
    }

    if (dm_present) {
        uint64_t aff_id = br_get_ue(&br);
        uint64_t cur_id = br_get_ue(&br);
        uint64_t srf    = br_get_ue(&br);
        (void)aff_id;
        col->dm_metadata_id = (uint8_t)cur_id;
        col->scene_refresh_flag = (uint8_t)srf;
        for (int i = 0; i < 9; i++) {
            int16_t m_ycc = (int16_t)br_get_sbits(&br, 16u);
            col->ycc_to_rgb_matrix[i] = (AVRational){m_ycc, 8192};
        }
        for (int i = 0; i < 3; i++) {
            uint32_t off_raw = (uint32_t)br_get_bits(&br, 32u);
            col->ycc_to_rgb_offset[i] = make_offset_q28(off_raw);
        }
        for (int i = 0; i < 9; i++) {
            int16_t m_lms = (int16_t)br_get_sbits(&br, 16u);
            col->rgb_to_lms_matrix[i] = (AVRational){m_lms, 16384};
        }
        col->signal_eotf            = (uint16_t)br_get_bits(&br, 16u);
        col->signal_eotf_param0     = (uint16_t)br_get_bits(&br, 16u);
        col->signal_eotf_param1     = (uint16_t)br_get_bits(&br, 16u);
        col->signal_eotf_param2     = (uint32_t)br_get_bits(&br, 32u);
        col->signal_bit_depth       = (uint8_t)br_get_bits(&br, 5u);
        col->signal_color_space     = (uint8_t)br_get_bits(&br, 2u);
        col->signal_chroma_format   = (uint8_t)br_get_bits(&br, 2u);
        col->signal_full_range_flag = (uint8_t)br_get_bits(&br, 2u);
        col->source_min_pq          = (uint16_t)br_get_bits(&br, 12u);
        col->source_max_pq          = (uint16_t)br_get_bits(&br, 12u);
        col->source_diagonal        = (uint16_t)br_get_bits(&br, 10u);

        uint64_t n_ext = br_get_ue(&br);
        if (n_ext > AV_DOVI_MAX_EXT_BLOCKS) { av_free(m); return false; }
        br_align_byte(&br);

        m->num_ext_blocks = 0;
        for (uint64_t e = 0u; e < n_ext; e++) {
            uint64_t ext_len = br_get_ue(&br);
            uint8_t  ext_lvl = (uint8_t)br_get_bits(&br, 8u);
            if (ext_len > 32u) { av_free(m); return false; }
            uint8_t raw_ext[32] = {0};
            for (size_t b = 0u; b < (size_t)ext_len; b++) {
                raw_ext[b] = (uint8_t)br_get_bits(&br, 8u);
            }
            AVDOVIDmData *dst = av_dovi_get_ext(m, m->num_ext_blocks++);
            if (!parse_ext_block(dst, ext_lvl, raw_ext, (size_t)ext_len)) {
                av_free(m);
                return false;
            }
        }
    }

    br_align_byte(&br);
    if (br.overflow || !dvbridge_metadata_bounds(m, meta_sz)) {
        av_free(m);
        return false;
    }

    dijun_hdr_profile_t prof = dijun_cb1_detect_profile(m, meta_sz);
    *out_metadata = m;
    *out_metadata_bytes = meta_sz;
    if (out_profile) *out_profile = prof;
    return true;
}

static void split_signed_fixed(int64_t coef, unsigned denom, int64_t *out_ip, uint64_t *out_fp)
{
    uint64_t mask = (1ULL << denom) - 1ULL;
    if (coef >= 0) {
        *out_ip = coef >> denom;
        *out_fp = (uint64_t)coef & mask;
    } else {
        uint64_t u = (uint64_t)coef;
        uint64_t fp = u & mask;
        int64_t ip = (coef - (int64_t)fp) / ((int64_t)1 << denom);
        *out_ip = ip;
        *out_fp = fp;
    }
}

static bool serialize_ext_block(const AVDOVIDmData *ext, uint8_t raw_out[32], size_t *out_len)
{
    memset(raw_out, 0, 32u);
    if (ext->dvbridge_raw_magic == DVBRIDGE_RAW_MAGIC_ABDV &&
        ext->dvbridge_original_length > 0u && ext->dvbridge_original_length <= 32u) {
        memcpy(raw_out, ext->dvbridge_original_bytes, ext->dvbridge_original_length);
        *out_len = ext->dvbridge_original_length;
        return true;
    }
    rpu_bitwriter_t bw = { .buf = raw_out, .byte_cap = 32u, .bit_pos = 0u, .overflow = false };
    switch (ext->level) {
    case 1:
        bw_put_bits(&bw, 12u, ext->l1.min_pq);
        bw_put_bits(&bw, 12u, ext->l1.max_pq);
        bw_put_bits(&bw, 12u, ext->l1.avg_pq);
        bw_align_zero(&bw);
        *out_len = 5u;
        break;
    case 2:
        bw_put_bits(&bw, 12u, ext->l2.target_max_pq);
        bw_put_bits(&bw, 12u, ext->l2.trim_slope);
        bw_put_bits(&bw, 12u, ext->l2.trim_offset);
        bw_put_bits(&bw, 12u, ext->l2.trim_power);
        bw_put_bits(&bw, 12u, ext->l2.trim_chroma_weight);
        bw_put_bits(&bw, 12u, ext->l2.trim_saturation_gain);
        bw_put_sbits(&bw, 13u, ext->l2.ms_weight);
        bw_align_zero(&bw);
        *out_len = 11u;
        break;
    case 3:
        bw_put_bits(&bw, 12u, ext->l3.min_pq_offset);
        bw_put_bits(&bw, 12u, ext->l3.max_pq_offset);
        bw_put_bits(&bw, 12u, ext->l3.avg_pq_offset);
        bw_align_zero(&bw);
        *out_len = 5u;
        break;
    case 4:
        bw_put_bits(&bw, 12u, ext->l4.anchor_pq);
        bw_put_bits(&bw, 12u, ext->l4.anchor_power);
        *out_len = 3u;
        break;
    case 5:
        bw_put_bits(&bw, 13u, ext->l5.left_offset);
        bw_put_bits(&bw, 13u, ext->l5.right_offset);
        bw_put_bits(&bw, 13u, ext->l5.top_offset);
        bw_put_bits(&bw, 13u, ext->l5.bottom_offset);
        bw_align_zero(&bw);
        *out_len = 7u;
        break;
    case 6:
        bw_put_bits(&bw, 16u, ext->l6.max_luminance);
        bw_put_bits(&bw, 16u, ext->l6.min_luminance);
        bw_put_bits(&bw, 16u, ext->l6.max_cll);
        bw_put_bits(&bw, 16u, ext->l6.max_fall);
        *out_len = 8u;
        break;
    case 8:
        bw_put_bits(&bw, 8u,  ext->l8.target_display_index);
        bw_put_bits(&bw, 12u, ext->l8.trim_slope);
        bw_put_bits(&bw, 12u, ext->l8.trim_offset);
        bw_put_bits(&bw, 12u, ext->l8.trim_power);
        bw_put_bits(&bw, 12u, ext->l8.trim_chroma_weight);
        bw_put_bits(&bw, 12u, ext->l8.trim_saturation_gain);
        bw_put_bits(&bw, 12u, ext->l8.ms_weight);
        bw_put_bits(&bw, 12u, ext->l8.target_mid_contrast);
        bw_put_bits(&bw, 12u, ext->l8.clip_trim);
        bw_align_zero(&bw);
        *out_len = 13u;
        break;
    case 9:
        raw_out[0] = ext->l9.source_primary_index;
        *out_len = 1u;
        break;
    case 10:
        bw_put_bits(&bw, 8u,  ext->l10.target_display_index);
        bw_put_bits(&bw, 12u, ext->l10.target_max_pq);
        bw_put_bits(&bw, 12u, ext->l10.target_min_pq);
        bw_put_bits(&bw, 8u,  ext->l10.target_primary_index);
        *out_len = 5u;
        break;
    case 11:
        raw_out[0] = (uint8_t)(ext->l11.content_type & 0x0Fu);
        raw_out[1] = (uint8_t)(((ext->l11.whitepoint & 0x0Fu) << 4) |
                               ((ext->l11.reference_mode_flag ? 1u : 0u) << 3));
        raw_out[2] = 0u;
        raw_out[3] = 0u;
        *out_len = 4u;
        break;
    case 254:
        raw_out[0] = ext->l254.dm_mode;
        raw_out[1] = ext->l254.dm_version_index;
        *out_len = 2u;
        break;
    default:
        return false;
    }
    return !bw.overflow;
}

size_t dijun_cb1_synthesize_rpu_nal62(const AVDOVIMetadata *metadata,
                                      size_t metadata_bytes,
                                      uint8_t *out_nal,
                                      size_t out_cap)
{
    if (!metadata || !out_nal || out_cap < 32u || !dvbridge_metadata_bounds(metadata, metadata_bytes)) {
        return 0u;
    }
    const AVDOVIRpuDataHeader *hdr = av_dovi_get_header(metadata);
    const AVDOVIDataMapping   *map = av_dovi_get_mapping(metadata);
    const AVDOVIColorMetadata *col = av_dovi_get_color(metadata);
    if (hdr->bl_bit_depth < 8u || hdr->bl_bit_depth > 16u ||
        hdr->vdr_bit_depth < 8u || hdr->vdr_bit_depth > 16u ||
        hdr->coef_log2_denom > 23u) {
        return 0u;
    }

    uint8_t rbsp[DIJUN_RPU_MAX_RBSP];
    memset(rbsp, 0, sizeof(rbsp));
    rbsp[0] = 0x19u; /* dynamic HDR RPU prefix */

    rpu_bitwriter_t bw = {
        .buf = rbsp + 1u,
        .byte_cap = sizeof(rbsp) - 8u,
        .bit_pos = 0u,
        .overflow = false
    };

    const unsigned denom = hdr->coef_log2_denom ? hdr->coef_log2_denom : 23u;
    const uint8_t el_depth = (hdr->el_bit_depth >= 8u && hdr->el_bit_depth <= 16u) ? hdr->el_bit_depth : 10u;
    const uint64_t ext_map = ((uint64_t)(hdr->ext_mapping_idc_5_7 & 0x07u) << 5u) |
                             (uint64_t)(hdr->ext_mapping_idc_0_4 & 0x1Fu);
    const uint64_t el_raw  = (ext_map << 4u) | (uint64_t)(el_depth - 8u);

    bw_put_bits(&bw, 6u,  2u); /* rpu_type = 2 */
    bw_put_bits(&bw, 11u, hdr->rpu_format ? hdr->rpu_format : 18u);
    bw_put_bits(&bw, 4u,  hdr->vdr_rpu_profile);
    bw_put_bits(&bw, 4u,  hdr->vdr_rpu_level);
    bw_put_bits(&bw, 1u,  1u); /* vdr_seq_info_present_flag */
    bw_put_bits(&bw, 1u,  hdr->chroma_resampling_explicit_filter_flag ? 1u : 0u);
    bw_put_bits(&bw, 2u,  0u); /* coef_data_type = 0 */
    bw_put_ue(&bw, denom);
    bw_put_bits(&bw, 2u,  hdr->vdr_rpu_normalized_idc ? hdr->vdr_rpu_normalized_idc : 1u);
    bw_put_bits(&bw, 1u,  hdr->bl_video_full_range_flag ? 1u : 0u);
    bw_put_ue(&bw, (uint64_t)(hdr->bl_bit_depth - 8u));
    bw_put_ue(&bw, el_raw);
    bw_put_ue(&bw, (uint64_t)(hdr->vdr_bit_depth - 8u));
    bw_put_bits(&bw, 1u,  hdr->spatial_resampling_filter_flag ? 1u : 0u);
    bw_put_bits(&bw, 3u,  0u);
    bw_put_bits(&bw, 1u,  hdr->el_spatial_resampling_filter_flag ? 1u : 0u);
    bw_put_bits(&bw, 1u,  hdr->disable_residual_flag ? 1u : 0u);

    bw_put_bits(&bw, 1u,  1u); /* vdr_dm_metadata_present_flag */
    bw_put_bits(&bw, 1u,  0u); /* use_prev_vdr_rpu_flag */
    bw_put_ue(&bw, map->vdr_rpu_id);
    bw_put_ue(&bw, map->mapping_color_space);
    bw_put_ue(&bw, map->mapping_chroma_format_idc);

    for (int c = 0; c < 3; c++) {
        const AVDOVIReshapingCurve *cv = &map->curves[c];
        if (cv->num_pivots < 2u || cv->num_pivots > (AV_DOVI_MAX_PIECES + 1)) return 0u;
        bw_put_ue(&bw, (uint64_t)(cv->num_pivots - 2u));
        uint16_t prev = 0u;
        for (uint8_t i = 0u; i < cv->num_pivots; i++) {
            if (cv->pivots[i] < prev) return 0u;
            bw_put_bits(&bw, hdr->bl_bit_depth, (uint64_t)(cv->pivots[i] - prev));
            prev = cv->pivots[i];
        }
    }

    if (!hdr->disable_residual_flag) {
        bw_put_bits(&bw, 3u, 0u); /* AV_DOVI_NLQ_LINEAR_DZ */
        bw_put_bits(&bw, 1u, 0u); /* 2 pivots */
    }

    bw_put_ue(&bw, 0u); /* num_x_partitions_minus1 */
    bw_put_ue(&bw, 0u); /* num_y_partitions_minus1 */

    for (int c = 0; c < 3; c++) {
        const AVDOVIReshapingCurve *cv = &map->curves[c];
        for (uint8_t p = 0u; p + 1u < cv->num_pivots; p++) {
            if (cv->mapping_idc[p] == AV_DOVI_MAPPING_POLYNOMIAL) {
                uint8_t ord = cv->poly_order[p] ? cv->poly_order[p] : 1u;
                if (ord > 2u) return 0u;
                bw_put_ue(&bw, AV_DOVI_MAPPING_POLYNOMIAL);
                bw_put_ue(&bw, (uint64_t)(ord - 1u));
                bw_put_bits(&bw, 1u, 0u);
                for (uint8_t k = 0u; k <= ord; k++) {
                    int64_t ip = 0; uint64_t fp = 0u;
                    split_signed_fixed(cv->poly_coef[p][k], denom, &ip, &fp);
                    bw_put_se(&bw, ip);
                    bw_put_bits(&bw, denom, fp);
                }
            } else if (cv->mapping_idc[p] == AV_DOVI_MAPPING_MMR) {
                uint8_t ord = cv->mmr_order[p];
                if (ord < 1u || ord > 3u) return 0u;
                bw_put_ue(&bw, AV_DOVI_MAPPING_MMR);
                bw_put_bits(&bw, 2u, (uint64_t)(ord - 1u));
                int64_t cip = 0; uint64_t cfp = 0u;
                split_signed_fixed(cv->mmr_constant[p], denom, &cip, &cfp);
                bw_put_se(&bw, cip);
                bw_put_bits(&bw, denom, cfp);
                for (uint8_t o = 0u; o < ord; o++) {
                    for (int t = 0; t < 7; t++) {
                        int64_t mip = 0; uint64_t mfp = 0u;
                        split_signed_fixed(cv->mmr_coef[p][o][t], denom, &mip, &mfp);
                        bw_put_se(&bw, mip);
                        bw_put_bits(&bw, denom, mfp);
                    }
                }
            } else {
                return 0u;
            }
        }
    }

    if (!hdr->disable_residual_flag) {
        uint64_t mask = (1ULL << denom) - 1ULL;
        for (int c = 0; c < 3; c++) {
            const AVDOVINLQParams *nq = &map->nlq[c];
            bw_put_bits(&bw, el_depth, nq->nlq_offset);
            bw_put_ue(&bw, nq->vdr_in_max >> denom);
            bw_put_bits(&bw, denom, nq->vdr_in_max & mask);
            bw_put_ue(&bw, nq->linear_deadzone_slope >> denom);
            bw_put_bits(&bw, denom, nq->linear_deadzone_slope & mask);
            bw_put_ue(&bw, nq->linear_deadzone_threshold >> denom);
            bw_put_bits(&bw, denom, nq->linear_deadzone_threshold & mask);
        }
    }

    bw_put_ue(&bw, col->dm_metadata_id);
    bw_put_ue(&bw, col->dm_metadata_id);
    bw_put_ue(&bw, col->scene_refresh_flag);
    for (int i = 0; i < 9; i++) {
        int64_t v = (col->ycc_to_rgb_matrix[i].den > 0)
                        ? ((int64_t)col->ycc_to_rgb_matrix[i].num * 8192 / col->ycc_to_rgb_matrix[i].den)
                        : 0;
        bw_put_sbits(&bw, 16u, v);
    }
    for (int i = 0; i < 3; i++) {
        bw_put_bits(&bw, 32u, encode_offset_q28(col->ycc_to_rgb_offset[i]));
    }
    for (int i = 0; i < 9; i++) {
        int64_t v = (col->rgb_to_lms_matrix[i].den > 0)
                        ? ((int64_t)col->rgb_to_lms_matrix[i].num * 16384 / col->rgb_to_lms_matrix[i].den)
                        : 0;
        bw_put_sbits(&bw, 16u, v);
    }
    bw_put_bits(&bw, 16u, col->signal_eotf);
    bw_put_bits(&bw, 16u, col->signal_eotf_param0);
    bw_put_bits(&bw, 16u, col->signal_eotf_param1);
    bw_put_bits(&bw, 32u, col->signal_eotf_param2);
    bw_put_bits(&bw, 5u,  col->signal_bit_depth);
    bw_put_bits(&bw, 2u,  col->signal_color_space);
    bw_put_bits(&bw, 2u,  col->signal_chroma_format);
    bw_put_bits(&bw, 2u,  col->signal_full_range_flag);
    bw_put_bits(&bw, 12u, col->source_min_pq);
    bw_put_bits(&bw, 12u, col->source_max_pq);
    bw_put_bits(&bw, 10u, col->source_diagonal);

    if (metadata->num_ext_blocks < 0 || metadata->num_ext_blocks > AV_DOVI_MAX_EXT_BLOCKS) {
        return 0u;
    }
    bw_put_ue(&bw, (uint64_t)metadata->num_ext_blocks);
    bw_align_zero(&bw);

    for (int i = 0; i < metadata->num_ext_blocks; i++) {
        const AVDOVIDmData *ext = av_dovi_get_ext(metadata, i);
        uint8_t raw_ext[32];
        size_t ext_len = 0u;
        if (!serialize_ext_block(ext, raw_ext, &ext_len)) return 0u;
        bw_put_ue(&bw, ext_len);
        bw_put_bits(&bw, 8u, ext->level);
        for (size_t b = 0u; b < ext_len; b++) {
            bw_put_bits(&bw, 8u, raw_ext[b]);
        }
    }

    bw_align_zero(&bw);
    if (bw.overflow) return 0u;

    size_t payload_bytes = bw.bit_pos >> 3;
    uint32_t crc = rpu_crc32_ieee_msb(rbsp + 1u, payload_bytes);
    size_t rbsp_total = 1u + payload_bytes;
    if (rbsp_total + 5u > sizeof(rbsp)) return 0u;
    rbsp[rbsp_total++] = (uint8_t)(crc >> 24);
    rbsp[rbsp_total++] = (uint8_t)(crc >> 16);
    rbsp[rbsp_total++] = (uint8_t)(crc >> 8);
    rbsp[rbsp_total++] = (uint8_t)crc;
    rbsp[rbsp_total++] = 0x80u;

    /* Emit Annex-B 0x00 0x00 0x00 0x01 + HEVC NAL_UNSPEC62 (0x7C, 0x01) + EBSP with 0x03 prevention */
    if (out_cap < 8u) return 0u;
    size_t out_n = 0u;
    out_nal[out_n++] = 0x00u;
    out_nal[out_n++] = 0x00u;
    out_nal[out_n++] = 0x00u;
    out_nal[out_n++] = 0x01u;
    out_nal[out_n++] = 0x7Cu; /* (62 << 1) */
    out_nal[out_n++] = 0x01u; /* nuh_layer_id=0, nuh_temporal_id_plus1=1 */

    unsigned zero_run = 0u;
    for (size_t i = 0u; i < rbsp_total; i++) {
        uint8_t b = rbsp[i];
        if (zero_run >= 2u && b <= 0x03u) {
            if (out_n >= out_cap) return 0u;
            out_nal[out_n++] = 0x03u;
            zero_run = 0u;
        }
        if (out_n >= out_cap) return 0u;
        out_nal[out_n++] = b;
        if (b == 0x00u) zero_run++;
        else zero_run = 0u;
    }
    return out_n;
}

/* ---- Dual-VC8000D BL + EL + RPU Timestamp Synchronizer ---- */

typedef struct sync_frame_slot {
    bool      valid;
    int64_t   pts_us;
    uintptr_t token;
} sync_frame_slot_t;

typedef struct sync_rpu_slot {
    bool                 valid;
    int64_t              pts_us;
    AVDOVIMetadata      *meta;
    size_t               meta_bytes;
    dijun_hdr_profile_t profile;
} sync_rpu_slot_t;

struct dijun_cb1_dual_sync {
    pthread_mutex_t   mu;
    bool              require_el;
    int64_t           tolerance_us;
    sync_frame_slot_t bl[DIJUN_CB1_SYNC_RING_CAP];
    sync_frame_slot_t el[DIJUN_CB1_SYNC_RING_CAP];
    sync_rpu_slot_t   rpu[DIJUN_CB1_SYNC_RING_CAP];
};

dijun_cb1_dual_sync_t *dijun_cb1_dual_sync_create(bool require_el, int64_t tolerance_us)
{
    dijun_cb1_dual_sync_t *s = (dijun_cb1_dual_sync_t *)calloc(1u, sizeof(*s));
    if (!s) return NULL;
    if (pthread_mutex_init(&s->mu, NULL) != 0) {
        free(s);
        return NULL;
    }
    s->require_el = require_el;
    s->tolerance_us = (tolerance_us >= 0) ? tolerance_us : 2000;
    return s;
}

static void clear_sync_locked(dijun_cb1_dual_sync_t *s)
{
    memset(s->bl, 0, sizeof(s->bl));
    memset(s->el, 0, sizeof(s->el));
    for (size_t i = 0u; i < DIJUN_CB1_SYNC_RING_CAP; i++) {
        if (s->rpu[i].valid && s->rpu[i].meta) {
            av_free(s->rpu[i].meta);
        }
        s->rpu[i].valid = false;
        s->rpu[i].meta = NULL;
        s->rpu[i].meta_bytes = 0u;
    }
}

void dijun_cb1_dual_sync_reset(dijun_cb1_dual_sync_t *sync)
{
    if (!sync) return;
    pthread_mutex_lock(&sync->mu);
    clear_sync_locked(sync);
    pthread_mutex_unlock(&sync->mu);
}

void dijun_cb1_dual_sync_destroy(dijun_cb1_dual_sync_t *sync)
{
    if (!sync) return;
    pthread_mutex_lock(&sync->mu);
    clear_sync_locked(sync);
    pthread_mutex_unlock(&sync->mu);
    pthread_mutex_destroy(&sync->mu);
    free(sync);
}

static void insert_frame_slot(sync_frame_slot_t ring[DIJUN_CB1_SYNC_RING_CAP],
                              int64_t pts_us, uintptr_t token)
{
    size_t oldest_idx = 0u;
    int64_t oldest_pts = INT64_MAX;
    for (size_t i = 0u; i < DIJUN_CB1_SYNC_RING_CAP; i++) {
        if (!ring[i].valid) {
            ring[i].valid = true;
            ring[i].pts_us = pts_us;
            ring[i].token = token;
            return;
        }
        if (ring[i].pts_us < oldest_pts) {
            oldest_pts = ring[i].pts_us;
            oldest_idx = i;
        }
    }
    ring[oldest_idx].valid = true;
    ring[oldest_idx].pts_us = pts_us;
    ring[oldest_idx].token = token;
}

bool dijun_cb1_dual_sync_push_bl(dijun_cb1_dual_sync_t *sync, int64_t pts_us, uintptr_t bl_token)
{
    if (!sync) return false;
    pthread_mutex_lock(&sync->mu);
    insert_frame_slot(sync->bl, pts_us, bl_token);
    pthread_mutex_unlock(&sync->mu);
    return true;
}

bool dijun_cb1_dual_sync_push_el(dijun_cb1_dual_sync_t *sync, int64_t pts_us, uintptr_t el_token)
{
    if (!sync) return false;
    pthread_mutex_lock(&sync->mu);
    insert_frame_slot(sync->el, pts_us, el_token);
    pthread_mutex_unlock(&sync->mu);
    return true;
}

bool dijun_cb1_dual_sync_push_rpu(dijun_cb1_dual_sync_t *sync, int64_t pts_us,
                                  const uint8_t *rpu_nal, size_t rpu_len)
{
    if (!sync || !rpu_nal || rpu_len == 0u) return false;
    AVDOVIMetadata *meta = NULL;
    size_t meta_bytes = 0u;
    dijun_hdr_profile_t prof = DIJUN_HDR_PROFILE_UNKNOWN;
    if (!dijun_cb1_parse_rpu_nal62(rpu_nal, rpu_len, &meta, &meta_bytes, &prof)) {
        return false;
    }

    pthread_mutex_lock(&sync->mu);
    size_t target = 0u;
    bool found_free = false;
    int64_t oldest_pts = INT64_MAX;
    for (size_t i = 0u; i < DIJUN_CB1_SYNC_RING_CAP; i++) {
        if (!sync->rpu[i].valid) {
            target = i;
            found_free = true;
            break;
        }
        if (sync->rpu[i].pts_us < oldest_pts) {
            oldest_pts = sync->rpu[i].pts_us;
            target = i;
        }
    }
    if (!found_free && sync->rpu[target].meta) {
        av_free(sync->rpu[target].meta);
    }
    sync->rpu[target].valid = true;
    sync->rpu[target].pts_us = pts_us;
    sync->rpu[target].meta = meta;
    sync->rpu[target].meta_bytes = meta_bytes;
    sync->rpu[target].profile = prof;
    pthread_mutex_unlock(&sync->mu);
    return true;
}

static inline int64_t abs_diff_i64(int64_t a, int64_t b)
{
    return (a >= b) ? (a - b) : (b - a);
}

bool dijun_cb1_dual_sync_pop_matched(dijun_cb1_dual_sync_t *sync,
                                     int64_t *out_pts_us,
                                     uintptr_t *out_bl_token,
                                     uintptr_t *out_el_token,
                                     AVDOVIMetadata **out_meta,
                                     size_t *out_meta_bytes,
                                     dijun_hdr_profile_t *out_profile)
{
    if (!sync || !out_meta || !out_meta_bytes) return false;
    pthread_mutex_lock(&sync->mu);

    /* Find the earliest valid BL slot that has a matching RPU (and EL if required by RPU/config) */
    int best_bl = -1, best_el = -1, best_rpu = -1;
    int64_t best_pts = INT64_MAX;

    for (size_t bi = 0u; bi < DIJUN_CB1_SYNC_RING_CAP; bi++) {
        if (!sync->bl[bi].valid || sync->bl[bi].pts_us >= best_pts) continue;
        int64_t bpts = sync->bl[bi].pts_us;

        int matched_rpu = -1;
        int64_t rpu_err = sync->tolerance_us + 1;
        for (size_t ri = 0u; ri < DIJUN_CB1_SYNC_RING_CAP; ri++) {
            if (!sync->rpu[ri].valid) continue;
            int64_t d = abs_diff_i64(bpts, sync->rpu[ri].pts_us);
            if (d <= sync->tolerance_us && d < rpu_err) {
                rpu_err = d;
                matched_rpu = (int)ri;
            }
        }
        if (matched_rpu < 0) continue;

        bool need_el = sync->require_el &&
                       (sync->rpu[matched_rpu].profile == DIJUN_HDR_PROFILE_7_FEL);
        int matched_el = -1;
        if (need_el) {
            int64_t el_err = sync->tolerance_us + 1;
            for (size_t ei = 0u; ei < DIJUN_CB1_SYNC_RING_CAP; ei++) {
                if (!sync->el[ei].valid) continue;
                int64_t d = abs_diff_i64(bpts, sync->el[ei].pts_us);
                if (d <= sync->tolerance_us && d < el_err) {
                    el_err = d;
                    matched_el = (int)ei;
                }
            }
            if (matched_el < 0) continue;
        }

        best_pts = bpts;
        best_bl  = (int)bi;
        best_el  = matched_el;
        best_rpu = matched_rpu;
    }

    if (best_bl < 0 || best_rpu < 0) {
        pthread_mutex_unlock(&sync->mu);
        return false;
    }

    if (out_pts_us) *out_pts_us = sync->bl[best_bl].pts_us;
    if (out_bl_token) *out_bl_token = sync->bl[best_bl].token;
    if (out_el_token) *out_el_token = (best_el >= 0) ? sync->el[best_el].token : 0u;
    *out_meta = sync->rpu[best_rpu].meta;
    *out_meta_bytes = sync->rpu[best_rpu].meta_bytes;
    if (out_profile) *out_profile = sync->rpu[best_rpu].profile;

    sync->bl[best_bl].valid = false;
    if (best_el >= 0) sync->el[best_el].valid = false;
    sync->rpu[best_rpu].valid = false;
    sync->rpu[best_rpu].meta = NULL;
    sync->rpu[best_rpu].meta_bytes = 0u;

    pthread_mutex_unlock(&sync->mu);
    return true;
}
