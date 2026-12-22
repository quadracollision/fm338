/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Within the optional firmware data region, above the stock update record.
 * A sector is writable by FM338 only if erased or marked as its own. */
#define FM338_SONG_FLASH_LO 0xF2000u
#define FM338_SONG_FLASH_HI 0xFC000u
