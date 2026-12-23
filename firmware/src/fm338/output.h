/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

/* FM338 speaker and jack only, after USB capture and MASTER. Convert Q15
 * to Q23 with 2x gain (+12 dB relative to the previous 7-bit shift).
 * Ease peaks above 75% towards full scale without wrapping or hard clipping. */
static inline int32_t fm338_dac(int32_t sample)
{
    int32_t mag = sample < 0 ? -sample : sample;
    if (mag <= 12288)
        return sample * 512;
    int32_t excess = mag - 12288;
    int32_t level = 24576 + (8192 * excess) / (4096 + excess);
    return (sample < 0 ? -level : level) * 256;
}
