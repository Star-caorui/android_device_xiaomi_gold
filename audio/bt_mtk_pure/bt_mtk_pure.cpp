/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "[BT]"

#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <log/log.h>

namespace {

constexpr int BT_MTK_OP_AUDIO_GET_CONFIG = 0;

// What the audio HAL reads back: the Bluetooth SCO audio interface, sample rate and PCM sync
// settings. Stock calls them hw_if, sample_rate, sync_format and sync_len.
struct AudioConfig {
    uint32_t values[4];
};
static_assert(sizeof(AudioConfig) == 16);

struct AudioConfigEntry {
    uint32_t chip_id;
    AudioConfig config;
};

// audio_conf_map in stock's library, in the same order.
constexpr AudioConfigEntry kAudioConfMap[] = {
        {0x6628, {{0, 0, 0, 0}}}, {0x6630, {{0, 0, 0, 0}}}, {0x6632, {{0, 0, 0, 0}}},
        {0x8163, {{3, 0, 0, 0}}}, {0x8127, {{3, 0, 0, 0}}}, {0x8167, {{3, 0, 0, 0}}},
        {0x6582, {{3, 0, 0, 0}}}, {0x6592, {{3, 0, 0, 0}}}, {0x6752, {{3, 0, 0, 0}}},
        {0x0321, {{3, 0, 0, 0}}}, {0x0335, {{3, 0, 0, 0}}}, {0x0337, {{3, 0, 0, 0}}},
        {0x6580, {{3, 0, 0, 0}}}, {0x6570, {{3, 0, 0, 0}}}, {0x6735, {{3, 0, 0, 0}}},
        {0x6755, {{3, 0, 0, 0}}}, {0x6797, {{3, 0, 0, 0}}}, {0x6757, {{3, 0, 0, 0}}},
        {0x6759, {{3, 0, 0, 0}}}, {0x6763, {{3, 0, 0, 0}}}, {0x6758, {{3, 0, 0, 0}}},
        {0x6739, {{3, 0, 0, 0}}}, {0x6771, {{3, 0, 0, 0}}}, {0x6775, {{3, 0, 0, 0}}},
        {0x6765, {{3, 0, 0, 0}}}, {0x3967, {{3, 0, 0, 0}}}, {0x6761, {{3, 0, 0, 0}}},
        {0x8168, {{3, 0, 0, 0}}}, {0x6768, {{3, 0, 0, 0}}}, {0x6779, {{3, 0, 0, 0}}},
        {0x6781, {{3, 0, 0, 0}}}, {0x6855, {{3, 0, 0, 0}}}, {0x6785, {{3, 0, 0, 0}}},
        {0x6885, {{3, 0, 0, 0}}}, {0x6893, {{3, 0, 0, 0}}}, {0x6877, {{3, 0, 0, 0}}},
        {0x6983, {{3, 0, 0, 0}}}, {0x6879, {{3, 0, 0, 0}}}, {0x6895, {{3, 0, 0, 0}}},
        {0x6886, {{3, 0, 0, 0}}}, {0x6897, {{3, 0, 0, 0}}}, {0x6878, {{3, 0, 0, 0}}},
        {0x6899, {{3, 0, 0, 0}}}, {0x6873, {{3, 0, 0, 0}}}, {0x6853, {{3, 0, 0, 0}}},
        {0x6833, {{3, 0, 0, 0}}}, {0x6985, {{1, 0, 0, 0}}}, {0x6989, {{1, 0, 0, 0}}},
        {0x6991, {{4, 0, 0, 0}}},
};

// Waits up to 5 s for the connectivity driver, then reads the chip IDs. Returns -1 if the
// driver never became ready, 0 otherwise (even if the IDs could not be read).
int wait_connsys_ready(uint32_t* chip_id, uint32_t* adie_id) {
    char value[PROPERTY_VALUE_MAX] = {};
    int retry = 0;

    for (;;) {
        // Like stock, only the first three characters are compared.
        if (property_get("vendor.connsys.driver.ready", value, nullptr) != 0 && value[0] == 'y' &&
            value[1] == 'e' && value[2] == 's') {
            property_get("persist.vendor.connsys.chipid", value, nullptr);
            *chip_id = strtoul(value, nullptr, 16);
            if (*chip_id == 0) {
                ALOGE("%s: pChipId strtoul error", __func__);
            }
            if (property_get("vendor.connsys.bt.adie.chipid", value, nullptr) == 0) {
                property_get("vendor.connsys.adie.chipid", value, nullptr);
            }
            *adie_id = strtoul(value, nullptr, 16);
            if (*adie_id == 0) {
                ALOGE("%s: pAdieId strtoul error", __func__);
            }
            break;
        }
        usleep(500000);
        if (++retry == 10) {
            break;
        }
    }

    ALOGD("%s: wait connsys.driver.ready retry = %d\n", __func__, retry);
    return retry > 9 ? -1 : 0;
}

int bt_get_audio_configuration(AudioConfig* config) {
    uint32_t chip_id = 0;
    uint32_t adie_id = 0;

    ALOGD("%s: BT_MTK_OP_AUDIO_GET_CONFIG\n", __func__);

    // Stock waits a second time here and ignores the result.
    wait_connsys_ready(&chip_id, &adie_id);

    for (const AudioConfigEntry& entry : kAudioConfMap) {
        if (entry.chip_id == chip_id) {
            ALOGD("%s: Find chip %x\n", __func__, chip_id);
            *config = entry.config;
            return 0;
        }
    }

    ALOGE("%s: Current chip is not included in audio_conf_map\n", __func__);
    return -3;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) int mtk_bt_op(int op, void* param) {
    uint32_t chip_id;
    uint32_t adie_id;

    if (wait_connsys_ready(&chip_id, &adie_id) == -1) {
        ALOGE("%s: return -1 because wait_connsys_ready equal to -1\n", __func__);
        return -1;
    }

    if (op != BT_MTK_OP_AUDIO_GET_CONFIG) {
        ALOGE("%s: Unknown operation %d\n", __func__, op);
        return -1;
    }

    if (param == nullptr) {
        ALOGE("%s: BT_MTK_OP_AUDIO_GET_CONFIG have NULL as parameter\n", __func__);
        return -1;
    }

    return bt_get_audio_configuration(static_cast<AudioConfig*>(param));
}
