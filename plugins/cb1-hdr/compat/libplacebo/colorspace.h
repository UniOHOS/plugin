/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Minimal matched libplacebo 7.372.0 + CB1 patches colorspace header */
#ifndef LIBPLACEBO_COLORSPACE_H
#define LIBPLACEBO_COLORSPACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PL_HAVE_CB1_MASTER_REFERENCE 1
#define PL_HAVE_CB1_NATIVE_BOUNDS 1
#define PL_COLOR_HDR_BLACK 0.0001f

enum pl_color_system {
    PL_COLOR_SYSTEM_UNKNOWN = 0,
    PL_COLOR_SYSTEM_BT_601,
    PL_COLOR_SYSTEM_BT_709,
    PL_COLOR_SYSTEM_BT_2020_NC,
    PL_COLOR_SYSTEM_DOLBYVISION,
    PL_COLOR_SYSTEM_RGB,
};

enum pl_color_levels {
    PL_COLOR_LEVELS_UNKNOWN = 0,
    PL_COLOR_LEVELS_LIMITED,
    PL_COLOR_LEVELS_FULL,
};

enum pl_color_primaries {
    PL_COLOR_PRIM_UNKNOWN = 0,
    PL_COLOR_PRIM_BT_709,
    PL_COLOR_PRIM_BT_2020,
    PL_COLOR_PRIM_DISPLAY_P3,
    PL_COLOR_PRIM_DCI_P3,
    PL_COLOR_PRIM_ACES_AP0,
};

enum pl_color_transfer {
    PL_COLOR_TRC_UNKNOWN = 0,
    PL_COLOR_TRC_BT_1886,
    PL_COLOR_TRC_PQ,
    PL_COLOR_TRC_HLG,
    PL_COLOR_TRC_LINEAR,
    PL_COLOR_TRC_GAMMA26,
};

enum pl_chroma_location {
    PL_CHROMA_UNKNOWN = 0,
    PL_CHROMA_LEFT,
    PL_CHROMA_CENTER,
    PL_CHROMA_TOP_LEFT,
    PL_CHROMA_TOP_CENTER,
    PL_CHROMA_BOTTOM_LEFT,
    PL_CHROMA_BOTTOM_CENTER,
};

enum pl_hdr_scaling {
    PL_HDR_NITS = 0,
    PL_HDR_PQ   = 1,
};

struct pl_cie_xy {
    float x, y;
};

struct pl_raw_primaries {
    struct pl_cie_xy red, green, blue, white;
};

typedef struct pl_matrix3x3 {
    float m[3][3];
} pl_matrix3x3;

struct pl_hdr_metadata {
    struct pl_raw_primaries prim;
    float min_luma;
    float max_luma;
    float max_cll;
    float max_fall;
    float max_pq_y;
    float avg_pq_y;
};

struct pl_color_space {
    enum pl_color_primaries primaries;
    enum pl_color_transfer transfer;
    struct pl_hdr_metadata hdr;
};

struct pl_bit_encoding {
    int sample_depth;
    int color_depth;
    int bit_shift;
};

struct pl_cb1_dovi_component {
    uint8_t num_pivots, method[8], order[8];
    uint16_t pivots[9];
    int64_t poly[8][3], constant[8], mmr[8][3][7];
};

struct pl_cb1_dovi_reference {
    uint32_t contract;
    uint8_t bl_depth, el_depth, output_depth, denom;
    bool residual;
    struct pl_cb1_dovi_component comp[3];
    struct {
        uint16_t offset;
        uint64_t slope, threshold, maximum;
    } nlq[3];
};

#define PL_CB1_DOVI_REFERENCE_ABI ((PL_HAVE_CB1_MASTER_REFERENCE << 16) | (unsigned)sizeof(struct pl_cb1_dovi_reference))

struct pl_dovi_metadata {
    float nonlinear_offset[3];
    float nonlinear[3][3];
    float linear[3][3];
    bool nlq_active;
    bool cb1_native_bounds;
    float cb1_nlq_max[3];
};

struct pl_color_repr {
    enum pl_color_system sys;
    enum pl_color_levels levels;
    struct pl_bit_encoding bits;
    const struct pl_dovi_metadata *dovi;
};

static const struct pl_color_space pl_color_space_unknown = {0};
static const struct pl_color_repr pl_color_repr_rgb = {
    .sys = PL_COLOR_SYSTEM_RGB,
    .levels = PL_COLOR_LEVELS_FULL,
};

const struct pl_raw_primaries *pl_raw_primaries_get(enum pl_color_primaries prim);
bool pl_primaries_valid(const struct pl_raw_primaries *prim);
float pl_hdr_rescale(enum pl_hdr_scaling from, enum pl_hdr_scaling to, float x);
unsigned pl_cb1_dovi_reference_abi(void);

#endif /* LIBPLACEBO_COLORSPACE_H */
