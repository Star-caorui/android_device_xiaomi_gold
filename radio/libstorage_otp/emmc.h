/*
 * Copyright (C) 2021 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __EMMC_H_
#define __EMMC_H_

#include <linux/mmc/ioctl.h>
#include "storage_otp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MMC_RSP_SPI_S1 (1 << 7)
#define MMC_RSP_SPI_S2 (1 << 8)
#define MMC_RSP_SPI_B4 (1 << 9)
#define MMC_RSP_SPI_BUSY (1 << 10)

#define MMC_RSP_OPCODE (1 << 4)
#define MMC_RSP_BUSY (1 << 3)
#define MMC_RSP_CRC (1 << 2)
#define MMC_RSP_136 (1 << 1)
#define MMC_RSP_PRESENT (1 << 0)

#define MMC_CMD_MASK (3 << 5)
#define MMC_CMD_BCR (3 << 5)
#define MMC_CMD_BC (2 << 5)
#define MMC_CMD_ADTC (1 << 5)
#define MMC_CMD_AC (0 << 5)

#define MMC_SWITCH 6
#define MMC_SEND_STATUS 13
#define MMC_READ_SINGLE_BLOCK 17
#define MMC_READ_MULTIPLE_BLOCK 18
#define MMC_SET_BLOCK_COUNT 23
#define MMC_WRITE_BLOCK 24
#define MMC_SET_WRITE_PROT 28
#define MMC_CLR_WRITE_PROT 29
#define MMC_SEND_WRITE_PROT 30
#define MMC_SEND_WRITE_PROT_TYPE 31

#define MMC_RSP_NONE (0)
#define MMC_RSP_R1 (MMC_RSP_PRESENT | MMC_RSP_CRC | MMC_RSP_OPCODE)
#define MMC_RSP_R1B (MMC_RSP_PRESENT | MMC_RSP_CRC | MMC_RSP_OPCODE | MMC_RSP_BUSY)

#define MMC_RSP_SPI_R1 (MMC_RSP_SPI_S1)
#define MMC_RSP_SPI_R1B (MMC_RSP_SPI_S1 | MMC_RSP_SPI_BUSY)

#define EXT_CSD_USR_WP 171
#define EXT_CSD_CMD_SET_NORMAL (1 << 0)
#define EXT_CSD_CMD_SET_SECURE (1 << 1)
#define EXT_CSD_CMD_SET_CPSECURE (1 << 2)

#define EXT_CSD_USR_WP_DIS_PERM_PWD (1 << 7)
#define EXT_CSD_USR_WP_DIS_CD_PERM_WP (1 << 6)
#define EXT_CSD_USR_WP_DIS_PERM_WP (1 << 4)
#define EXT_CSD_USR_WP_DIS_PWR_WP (1 << 3)
#define EXT_CSD_USR_WP_EN_PERM_WP (1 << 2)
#define EXT_CSD_USR_WP_EN_PWR_WP (1)

#define MMC_SWITCH_MODE_WRITE_BYTE 0x03
#define MMC_SWITCH_MODE_CLEAR_BITS 0x02
#define MMC_SWITCH_MODE_SET_BITS 0x01
#define MMC_SWITCH_MODE_CMD_SET 0x00

int emmc_storage_init(struct otp* otp_device);

#ifdef __cplusplus
}
#endif

#endif /* __EMMC_H_ */
