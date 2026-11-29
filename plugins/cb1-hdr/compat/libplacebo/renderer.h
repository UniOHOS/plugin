/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Minimal matched libplacebo 7.372.0 + CB1 patches renderer header */
#ifndef LIBPLACEBO_RENDERER_H
#define LIBPLACEBO_RENDERER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <libplacebo/gpu.h>
#include <libplacebo/colorspace.h>

#define PL_HAVE_CB1_PROCESSING 10
#define PL_CB1_FEL_FILTER_API 2
#define PL_CB1_CHROMA_FILTER_API 1
#define PL_HAVE_CB1_LLDV_HOST 1

typedef struct pl_renderer_t *pl_renderer;

struct pl_hook {
    const void *priv;
};

typedef struct pl_rect2df {
    float x0, y0, x1, y1;
} pl_rect2df;

enum pl_field {
    PL_FIELD_NONE = 0,
};

struct pl_plane {
    pl_tex texture;
    int components;
    int component_mapping[4];
    float shift_x, shift_y;
    bool flipped;
};

struct pl_frame {
    int num_planes;
    struct pl_plane planes[4];
    struct pl_color_repr repr;
    struct pl_color_space color;
    pl_rect2df crop;
    int rotation;
    enum pl_field field;
    int num_overlays;
    const struct pl_frame *enhancement_layer;
};

struct pl_render_params {
    const struct pl_cb1_dovi_reference *cb1_dovi_reference;
    pl_buf cb1_lldv_host;
    bool cb1_dovi_transport;
    bool cb1_nearest_identity;
    bool cb1_stable_pq;
    bool cb1_fp32_scaler_lut;
    bool cb1_fast_chroma;
    bool cb1_dovi_linear;
    unsigned cb1_fel_filter;
    int min_fbo_precision;
    bool disable_linear_scaling;
    const void *sigmoid_params;
    const void *peak_detect_params;
    const void *dither_params;
    const void *frame_mixer;
    const struct pl_hook *const *hooks;
    int num_hooks;
};

static const struct pl_render_params pl_render_default_params = {0};

bool pl_cb1_dovi_reference_frame_supported(const struct pl_frame *frame, unsigned depth);
bool pl_render_image(pl_renderer rr, const struct pl_frame *image,
                     const struct pl_frame *target, const struct pl_render_params *params);
bool pl_render_image_cb1_active_rows(pl_renderer rr, const struct pl_frame *image,
                                     const struct pl_frame *target,
                                     const struct pl_render_params *params,
                                     int y0, int y1);

#endif /* LIBPLACEBO_RENDERER_H */
