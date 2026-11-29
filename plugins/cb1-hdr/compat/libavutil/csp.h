/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef AVUTIL_CSP_H
#define AVUTIL_CSP_H

#include "rational.h"

typedef struct AVCIExy {
    AVRational x;
    AVRational y;
} AVCIExy;

typedef struct AVPrimaryCoefficients {
    AVCIExy r;
    AVCIExy g;
    AVCIExy b;
} AVPrimaryCoefficients;

typedef struct AVColorPrimariesDesc {
    AVCIExy wp;
    AVPrimaryCoefficients prim;
} AVColorPrimariesDesc;

#endif /* AVUTIL_CSP_H */
