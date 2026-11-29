/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef AVUTIL_MEM_H
#define AVUTIL_MEM_H

#include <stddef.h>

void *av_mallocz(size_t size);
void av_free(void *ptr);

#endif /* AVUTIL_MEM_H */
