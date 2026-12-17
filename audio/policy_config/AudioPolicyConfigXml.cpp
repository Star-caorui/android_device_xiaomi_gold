/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AudioPolicyConfigXmlMTK"

#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include <cutils/properties.h>
#include <log/log.h>

namespace {

constexpr char kFunc[] = "MTK_audio_get_audio_policy_config_file";

constexpr char kDefaultConfig[] = "audio_policy_configuration.xml";
constexpr char kLegacyHalConfig[] = "audio_policy_configuration_bluetooth_legacy_hal.xml";
constexpr char kOffloadDisabledConfig[] = "audio_policy_configuration_a2dp_offload_disabled.xml";
constexpr char kOffloadCgConfig[] = "audio_policy_configuration_a2dp_offload_enable_cg_enable.xml";
constexpr char kOffloadCgBmsConfig[] =
        "audio_policy_configuration_a2dp_offload_enable_cg_enable_bms_enable.xml";
constexpr char kOffloadDisabledCgConfig[] =
        "audio_policy_configuration_a2dp_offload_disabled_cg_enabled.xml";
constexpr char kOffloadDisabledCgBmsConfig[] =
        "audio_policy_configuration_a2dp_offload_disabled_cg_enabled_bms_enable.xml";

// The directories are worked out once per process, as in stock.
const std::vector<std::string>& SearchDirs() {
    static const std::vector<std::string> dirs = [] {
        char sku[PROPERTY_VALUE_MAX] = {};
        if (property_get("ro.boot.product.vendor.sku", sku, "") > 0) {
            return std::vector<std::string>{"/odm/etc", std::string("/vendor/etc/audio/sku_") + sku,
                                            "/vendor/etc", "/system/etc"};
        }
        return std::vector<std::string>{"/odm/etc", "/vendor/etc", "/system/etc"};
    }();
    return dirs;
}

// The first readable <dir>/<name>, or an empty string.
std::string Find(const char* name) {
    for (const std::string& dir : SearchDirs()) {
        std::string path = dir + "/" + name;
        if (access(path.c_str(), R_OK) == 0) {
            return path;
        }
    }
    return {};
}

bool IsUmsCg(const char* mode) {
    return strncmp(mode, "ums-cg", 6) == 0;
}

bool LeOffloadEnabled() {
    return property_get_bool("ro.bluetooth.leaudio_offload.supported", false) &&
           !property_get_bool("persist.bluetooth.leaudio_offload.disabled", false);
}

}  // namespace

// Writes the path of the audio policy configuration to use into buf, without a terminating
// NUL; the caller passes a zeroed buffer. The order in which properties are read, and the
// cases that read them more than once, follow stock.
extern "C" __attribute__((visibility("default"))) void MTKGetAudioConfigFile(char* buf,
                                                                            int max_len) {
    if (buf == nullptr) {
        return;
    }

    const int vndk = property_get_int32("ro.vndk.version", 0);
    char le_mode[92] = {};
    char prop[PROPERTY_VALUE_MAX] = {};
    property_get("persist.vendor.bluetooth.leaudio_mode", prop, "off");
    strcpy(le_mode, (vndk == 33 || vndk == 31) ? prop : "off");
    if (vndk == 33 || vndk == 31) {
        ALOGD("%s bluetooth_le_mode %s, a2dp offload enabled %d", kFunc, le_mode,
              !property_get_bool("persist.bluetooth.a2dp_offload.disabled", false));
    }

    std::string path;
    if (property_get_bool("ro.bluetooth.a2dp_offload.supported", false)) {
        ALOGD("%s ro.bluetooth.a2dp_offload.supported true", kFunc);
        if (property_get_bool("persist.bluetooth.bluetooth_audio_hal.disabled", false) &&
            property_get_bool("persist.bluetooth.a2dp_offload.disabled", false)) {
            path = Find(kLegacyHalConfig);
            ALOGD("%s %d %s", kFunc, 95, kLegacyHalConfig);
        } else if (!property_get_bool("persist.bluetooth.a2dp_offload.disabled", false)) {
            ALOGD("%s %d a2dp offload enabled", kFunc, 98);
            if (LeOffloadEnabled()) {
                path = Find(kOffloadCgConfig);
                ALOGD("%s %d a2dp offload, cg-ums offload %s ", kFunc, 104, kOffloadCgConfig);
            } else if (IsUmsCg(le_mode)) {
                path = Find(kOffloadCgBmsConfig);
                if (vndk == 31 && !path.empty()) {
                    ALOGD("%s %d a2dp offload, cg-ums offload, BMS for S vendor %s ", kFunc, 112,
                          kOffloadCgBmsConfig);
                } else {
                    path = Find(kOffloadCgConfig);
                    ALOGD("%s %d a2dp offload, cg-ums offload %s ", kFunc, 118,
                          kOffloadCgConfig);
                }
            } else {
                path = Find(kDefaultConfig);
                ALOGD("%s %d a2dp non-offload, ums non offload %s", kFunc, 125, kDefaultConfig);
            }
        } else if (property_get_bool("persist.bluetooth.a2dp_offload.disabled", false)) {
            ALOGD("%s %d a2dp offload disable", kFunc, 128);
            if (LeOffloadEnabled()) {
                path = Find(kOffloadDisabledCgConfig);
                ALOGD("%s %d a2dp non offload, cg-ums offload %s ", kFunc, 134,
                      kOffloadDisabledCgConfig);
            } else if (IsUmsCg(le_mode)) {
                path = Find(kOffloadDisabledCgBmsConfig);
                if (vndk == 31 && !path.empty()) {
                    ALOGD("%s %d a2dp non offload, cg-ums offload, BMS for S vendor %s ", kFunc,
                          142, kOffloadDisabledCgBmsConfig);
                } else {
                    path = Find(kOffloadDisabledCgConfig);
                    ALOGD("%s %d a2dp non offload, cg-ums offload %s ", kFunc, 148,
                          kOffloadDisabledCgConfig);
                }
            } else {
                path = Find(kOffloadDisabledConfig);
                ALOGD("%s %d a2dp non-offload, ums non offload %s", kFunc, 155,
                      kOffloadDisabledConfig);
            }
        }
    } else if (property_get_bool("persist.bluetooth.bluetooth_audio_hal.disabled", false)) {
        path = Find(kLegacyHalConfig);
        ALOGD("%s %d %s", kFunc, 162, kLegacyHalConfig);
    } else {
        ALOGD("%s %d disable a2dp offload", kFunc, 165);
        if (LeOffloadEnabled()) {
            path = Find(kOffloadDisabledCgConfig);
            ALOGD("%s %d a2dp non offload, cg-ums offload %s ", kFunc, 171,
                  kOffloadDisabledCgConfig);
        } else if (IsUmsCg(le_mode)) {
            path = Find(kOffloadDisabledCgBmsConfig);
            if (vndk == 31 && !path.empty()) {
                ALOGD("%s %d  a2dp non offload, ums offload, cg offload, BMS for S vendor %s",
                      kFunc, 179, kOffloadDisabledCgBmsConfig);
            } else {
                path = Find(kOffloadDisabledCgConfig);
                ALOGD("%s %d  a2dp non offload, ums offload, cg offload %s", kFunc, 185,
                      kOffloadDisabledCgConfig);
            }
        } else {
            path = Find(kOffloadDisabledConfig);
            ALOGD("%s %d a2dp non offload, ums non offload %s ", kFunc, 191,
                  kOffloadDisabledConfig);
        }
    }

    if (path.empty()) {
        ALOGD(" %s, %d, a2dp offload, ums non-offload, use %s", kFunc, 195, kDefaultConfig);
        path = Find(kDefaultConfig);
    }

    // Stock compares the length with max_len sign-extended to 64 bits.
    memcpy(buf, path.data(), std::min(path.size(), static_cast<size_t>(static_cast<long>(max_len))));
}
