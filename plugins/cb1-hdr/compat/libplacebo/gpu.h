/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Minimal matched libplacebo 7.372.0 GPU header for CB1 core compilation on dijun ARM64 */
#ifndef LIBPLACEBO_GPU_H
#define LIBPLACEBO_GPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum pl_fmt_type {
    PL_FMT_UNKNOWN = 0,
    PL_FMT_UNORM,
    PL_FMT_SNORM,
    PL_FMT_UINT,
    PL_FMT_SINT,
    PL_FMT_FLOAT,
    PL_FMT_TYPE_COUNT
};

enum pl_fmt_caps {
    PL_FMT_CAP_SAMPLEABLE = 1 << 0,
    PL_FMT_CAP_LINEAR     = 1 << 1,
    PL_FMT_CAP_RENDERABLE = 1 << 2,
};

typedef struct pl_fmt_t {
    enum pl_fmt_type type;
    int num_components;
    int component_depth[4];
    int sample_order[4];
} *pl_fmt;

typedef struct pl_gpu_t {
    struct {
        int max_tex_2d_dim;
    } limits;
} *pl_gpu;

struct pl_tex_params {
    int w, h, d;
    pl_fmt format;
    bool sampleable;
    bool renderable;
    bool host_writable;
    const void *initial_data;
};

typedef struct pl_tex_t {
    struct pl_tex_params params;
} *pl_tex;

struct pl_buf_params {
    size_t size;
    bool storable;
};

typedef struct pl_buf_t {
    struct pl_buf_params params;
    uint8_t *data;
} *pl_buf;

#define pl_tex_params(...) (&(struct pl_tex_params) { __VA_ARGS__ })

pl_fmt pl_find_fmt(pl_gpu gpu, enum pl_fmt_type type, int num_comps,
                   int min_depth, int host_bits, enum pl_fmt_caps caps);
pl_tex pl_tex_create(pl_gpu gpu, const struct pl_tex_params *params);
void pl_tex_destroy(pl_gpu gpu, pl_tex *tex);

#endif /* LIBPLACEBO_GPU_H */
