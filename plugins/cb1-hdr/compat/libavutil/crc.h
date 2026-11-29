/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef AVUTIL_CRC_H
#define AVUTIL_CRC_H

#include <stddef.h>
#include <stdint.h>

typedef uint32_t AVCRC;

typedef enum {
    AV_CRC_32_IEEE = 3,
} AVCRCId;

const AVCRC *av_crc_get_table(AVCRCId crc_id);
uint32_t av_crc(const AVCRC *ctx, uint32_t crc, const uint8_t *buffer, size_t length);

#endif /* AVUTIL_CRC_H */
