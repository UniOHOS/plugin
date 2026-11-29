/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef AVUTIL_RATIONAL_H
#define AVUTIL_RATIONAL_H

#include <stdint.h>

typedef struct AVRational {
    int num;
    int den;
} AVRational;

static inline double av_q2d(AVRational a)
{
    return a.num / (double)a.den;
}

#endif /* AVUTIL_RATIONAL_H */
