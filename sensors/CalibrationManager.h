/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "hf_manager_io.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace android::hardware::sensors::V2_0::subhal::implementation {

class CalibrationManager {
  public:
    CalibrationManager() = default;

    // Loads calibration from /mnt/vendor/nvcfg/sensor (read-only) and /data/vendor/sensor,
    // sends HF_MANAGER_SENSOR_CONFIG_CALI packets to SCP, and subscribes to runtime
    // BIAS_ACTION / TEMP_ACTION / CALI_ACTION updates on hfFd.
    void applyInitialCalibration(int hfFd, const bool registered[HF_SENSOR_MAX]);

    // Processes BIAS_ACTION, TEMP_ACTION, and CALI_ACTION events from /dev/hf_manager.
    // Frequent runtime bias/temperature updates are cached in memory and throttled
    // before atomic persistence to /data/vendor/sensor.
    void handleCalibrationEvent(const hf_manager_event& ev, int64_t nowBoottimeNs);

    // Immediately persists any pending dirty runtime bias/temp state for hwType
    // (called when the corresponding physical sensor is disabled).
    void flushDirtyForHwSensor(uint8_t hwType, int64_t nowBoottimeNs);

    // Persists all dirty runtime bias/temp entries immediately.
    void flushAllDirty(int64_t nowBoottimeNs);

    void dump(std::ostringstream& os) const;

  private:
    struct DynamicEntry {
        const char* key = "";
        uint8_t hwType = 0;
        std::vector<int32_t> values;
        std::string loadedFrom;
        bool dirty = false;
        int64_t lastSavedNs = 0;
        uint64_t updateCount = 0;
        uint64_t saveCount = 0;
    };

    struct DownloadRecord {
        uint8_t hwType;
        const char* label;
        uint8_t length;
        bool ok;
        int err;
        std::string source;
    };

    static bool loadJsonInt32Array(const std::string& path, const char* key,
                                   std::vector<int32_t>* out, size_t expectedLen);
    static std::vector<int32_t> loadStaticCali(const char* key, size_t expectedLen,
                                               std::string* sourceOut);
    static std::vector<int32_t> loadDynamicBias(const char* key, size_t expectedLen,
                                                std::string* sourceOut);
    static bool saveJsonInt32ArrayAtomic(const char* key, const int32_t* data, size_t count);

    static int32_t detectMagPcba();
    static int32_t detectDisplayPanelVal(std::string* panelInfoOut);
    static bool sendConfigCali(int hfFd, uint8_t hwType, const int32_t* words, size_t wordCount,
                               int* errOut);
    static void enableCaliSubscription(int hfFd, unsigned long ioctlCmd, uint8_t hwType);

    void updateDynamicLocked(DynamicEntry* entry, const int32_t* newWords, size_t count,
                             int64_t nowBoottimeNs);
    void flushEntryLocked(DynamicEntry* entry, int64_t nowBoottimeNs);

    mutable std::mutex mMutex;
    DynamicEntry mAccBias{"acc_bias", HF_SENSOR_ACCELEROMETER, {}, "uninitialized", false, 0, 0, 0};
    DynamicEntry mGyroBias{"gyro_bias", HF_SENSOR_GYROSCOPE, {}, "uninitialized", false, 0, 0, 0};
    DynamicEntry mMagBias{"mag_bias", HF_SENSOR_MAGNETIC_FIELD, {}, "uninitialized", false, 0, 0, 0};
    DynamicEntry mGyroTemp{"gyro_temp", HF_SENSOR_GYROSCOPE, {}, "uninitialized", false, 0, 0, 0};

    int32_t mMagPcba = 0;
    int32_t mPanelVal = 0;
    std::string mPanelName;
    std::vector<DownloadRecord> mDownloadRecords;
};

}  // namespace android::hardware::sensors::V2_0::subhal::implementation
