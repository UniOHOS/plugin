/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef LIBPLACEBO_SHADERS_COLORSPACE_H
#define LIBPLACEBO_SHADERS_COLORSPACE_H

#include <libplacebo/colorspace.h>
#include <libplacebo/renderer.h>

struct pl_cb1_dovi_processing {
    uint32_t groups, narrow_components, poly_components;
    uint8_t bit_depth, denominator;
    struct pl_cb1_dovi_component components[3];
    pl_tex mmr_texture;
    pl_tex pq_texture[2];
};

#define PL_CB1_PROCESSING_ABI ((PL_HAVE_CB1_PROCESSING << 16) | (unsigned)sizeof(struct pl_cb1_dovi_processing))

unsigned pl_cb1_processing_abi(void);

#endif /* LIBPLACEBO_SHADERS_COLORSPACE_H */
