/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "CalibrationManager.h"

#include <android-base/file.h>
#include <android-base/properties.h>
#include <android-base/unique_fd.h>
#include <json/json.h>
#include <log/log.h>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <memory>

namespace android::hardware::sensors::V2_0::subhal::implementation {

namespace {

constexpr const char* kNvcfgSensorDir = "/mnt/vendor/nvcfg/sensor";
constexpr const char* kDataSensorDir = "/data/vendor/sensor";
constexpr const char* kPanelInfoPath = "/sys/class/mi_display/disp-DSI-0/panel_info";

// Throttle periodic runtime bias/temperature writes to /data/vendor/sensor to at most once
// per 60 seconds while active (and flush immediately on sensor disable).
constexpr int64_t kDynamicPersistIntervalNs = 60LL * 1000000000LL;
constexpr size_t kMaxJsonBytes = 65536;

constexpr int32_t kLightCfgCctCaliMagic = 103;
constexpr int32_t kLightCfgPanelMagic = 106;

}  // namespace

bool CalibrationManager::loadJsonInt32Array(const std::string& path, const char* key,
                                            std::vector<int32_t>* out, size_t expectedLen) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        static_cast<size_t>(st.st_size) > kMaxJsonBytes) {
        return false;
    }

    std::string content;
    if (!android::base::ReadFileToString(path, &content) || content.empty()) {
        return false;
    }

    Json::CharReaderBuilder builder;
    builder["collectComments"] = false;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    Json::Value root;
    std::string errs;
    if (!reader->parse(content.data(), content.data() + content.size(), &root, &errs)) {
        ALOGW("Ignoring malformed calibration JSON %s: %s", path.c_str(), errs.c_str());
        return false;
    }

    if (!root.isObject() || !root.isMember(key)) {
        return false;
    }
    const Json::Value& arr = root[key];
    if (!arr.isArray() || arr.empty()) {
        return false;
    }

    out->assign(expectedLen, 0);
    const size_t copyCount = std::min<size_t>(expectedLen, arr.size());
    for (size_t i = 0; i < copyCount; ++i) {
        if (!arr[static_cast<Json::ArrayIndex>(i)].isIntegral()) {
            return false;
        }
        int64_t v = arr[static_cast<Json::ArrayIndex>(i)].asInt64();
        v = std::clamp<int64_t>(v, INT32_MIN, INT32_MAX);
        (*out)[i] = static_cast<int32_t>(v);
    }
    return true;
}

std::vector<int32_t> CalibrationManager::loadStaticCali(const char* key, size_t expectedLen,
                                                        std::string* sourceOut) {
    std::vector<int32_t> values(expectedLen, 0);
    const std::string nvcfgPath = std::string(kNvcfgSensorDir) + "/" + key + ".json";
    if (loadJsonInt32Array(nvcfgPath, key, &values, expectedLen)) {
        if (sourceOut) *sourceOut = nvcfgPath;
        return values;
    }

    const std::string dataPath = std::string(kDataSensorDir) + "/" + key + ".json";
    if (loadJsonInt32Array(dataPath, key, &values, expectedLen)) {
        if (sourceOut) *sourceOut = dataPath;
        return values;
    }

    values.assign(expectedLen, 0);
    if (sourceOut) *sourceOut = "zero-default";
    return values;
}

std::vector<int32_t> CalibrationManager::loadDynamicBias(const char* key, size_t expectedLen,
                                                         std::string* sourceOut) {
    std::vector<int32_t> values(expectedLen, 0);
    const std::string dataPath = std::string(kDataSensorDir) + "/" + key + ".json";
    if (loadJsonInt32Array(dataPath, key, &values, expectedLen)) {
        if (sourceOut) *sourceOut = dataPath;
        return values;
    }

    // Read-only fallback to nvcfg for first boot after stock HAL.
    const std::string nvcfgPath = std::string(kNvcfgSensorDir) + "/" + key + ".json";
    if (loadJsonInt32Array(nvcfgPath, key, &values, expectedLen)) {
        if (sourceOut) *sourceOut = nvcfgPath;
        return values;
    }

    values.assign(expectedLen, 0);
    if (sourceOut) *sourceOut = "zero-default";
    return values;
}

bool CalibrationManager::saveJsonInt32ArrayAtomic(const char* key, const int32_t* data,
                                                  size_t count) {
    std::ostringstream json;
    json << "{\"" << key << "\": [";
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) json << ", ";
        json << data[i];
    }
    json << "]}\n";
    const std::string payload = json.str();

    const std::string finalPath = std::string(kDataSensorDir) + "/" + key + ".json";
    const std::string tmpPath = finalPath + ".tmp";

    android::base::unique_fd fd(
            TEMP_FAILURE_RETRY(open(tmpPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                                    S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP | S_IROTH)));
    if (fd.get() < 0) {
        ALOGW("Failed to open %s for writing: %s", tmpPath.c_str(), strerror(errno));
        return false;
    }

    if (!android::base::WriteFully(fd.get(), payload.data(), payload.size())) {
        ALOGW("Failed to write %s: %s", tmpPath.c_str(), strerror(errno));
        unlink(tmpPath.c_str());
        return false;
    }

    if (fsync(fd.get()) != 0) {
        ALOGW("Failed to fsync %s: %s", tmpPath.c_str(), strerror(errno));
    }
    fd.reset();

    if (rename(tmpPath.c_str(), finalPath.c_str()) != 0) {
        ALOGW("Failed to rename %s -> %s: %s", tmpPath.c_str(), finalPath.c_str(),
              strerror(errno));
        unlink(tmpPath.c_str());
        return false;
    }
    return true;
}

int32_t CalibrationManager::detectMagPcba() {
    const std::string dev = android::base::GetProperty("ro.product.device", "fail");
    if (dev.empty() || dev == "fail") {
        return 0;
    }
    if (dev == "gold") {
        return 3;
    }
    return 4;
}

int32_t CalibrationManager::detectDisplayPanelVal(std::string* panelInfoOut) {
    android::base::unique_fd fd(TEMP_FAILURE_RETRY(open(kPanelInfoPath, O_RDONLY | O_CLOEXEC)));
    if (fd.get() < 0) {
        if (panelInfoOut) *panelInfoOut = "unavailable";
        return 0;
    }

    char buf[64]{};
    const ssize_t n = TEMP_FAILURE_RETRY(read(fd.get(), buf, sizeof(buf) - 1));
    if (n <= 0) {
        if (panelInfoOut) *panelInfoOut = "empty";
        return 0;
    }
    buf[n] = '\0';

    std::string info(buf);
    while (!info.empty() && (info.back() == '\n' || info.back() == '\r')) {
        info.pop_back();
    }
    if (panelInfoOut) *panelInfoOut = info;

    if (info.find("dsi_n17_36_02_0a_dsc_vdo") != std::string::npos) {
        return 1;
    }
    if (info.find("dsi_n17_42_0d_0b_dsc_vdo") != std::string::npos) {
        return 2;
    }
    // Third-source panel (e.g. dsi_n17_36_0f_0c_dsc_vdo) defaults to 1 in stock HAL.
    return 1;
}

bool CalibrationManager::sendConfigCali(int hfFd, uint8_t hwType, const int32_t* words,
                                        size_t wordCount, int* errOut) {
    const size_t byteLen = wordCount * sizeof(int32_t);
    if (hfFd < 0 || byteLen > sizeof(hf_manager_cmd::data)) {
        if (errOut) *errOut = EINVAL;
        return false;
    }

    hf_manager_cmd cmd{};
    cmd.sensor_type = hwType;
    cmd.action = HF_MANAGER_SENSOR_CONFIG_CALI;
    cmd.down_sample = 0;
    cmd.length = static_cast<uint8_t>(byteLen);
    std::memcpy(cmd.data, words, byteLen);

    const ssize_t ret = TEMP_FAILURE_RETRY(write(hfFd, &cmd, sizeof(cmd)));
    if (!isHfWriteSuccess(ret)) {
        const int err = (ret < 0) ? errno : EIO;
        if (errOut) *errOut = err;
        ALOGW("CONFIG_CALI failed for hwType=%u len=%zu: ret=%zd errno=%d (%s)", hwType, byteLen,
              ret, err, strerror(err));
        return false;
    }
    if (errOut) *errOut = 0;
    return true;
}

void CalibrationManager::enableCaliSubscription(int hfFd, unsigned long ioctlCmd, uint8_t hwType) {
    hf_common_packet pkt{};
    pkt.sensor_type = hwType;
    pkt.status = true;
    if (TEMP_FAILURE_RETRY(ioctl(hfFd, ioctlCmd, &pkt)) < 0) {
        ALOGW("Calibration subscription ioctl 0x%lx failed for hwType=%u: %s", ioctlCmd, hwType,
              strerror(errno));
    }
}

void CalibrationManager::applyInitialCalibration(int hfFd, const bool registered[HF_SENSOR_MAX]) {
    std::lock_guard<std::mutex> lock(mMutex);
    mDownloadRecords.clear();

    mAccBias.values = loadDynamicBias("acc_bias", 3, &mAccBias.loadedFrom);
    mGyroBias.values = loadDynamicBias("gyro_bias", 3, &mGyroBias.loadedFrom);
    mMagBias.values = loadDynamicBias("mag_bias", 3, &mMagBias.loadedFrom);
    mGyroTemp.values = loadDynamicBias("gyro_temp", 6, &mGyroTemp.loadedFrom);

    // 1. ACCELEROMETER (1): [acc_bias[0..2], acc_cali[0..2]] (24 B)
    if (registered[HF_SENSOR_ACCELEROMETER]) {
        std::string calSrc;
        std::vector<int32_t> accCali = loadStaticCali("acc_cali", 3, &calSrc);
        int32_t payload[6] = {
                mAccBias.values[0], mAccBias.values[1], mAccBias.values[2],
                accCali[0],         accCali[1],         accCali[2],
        };
        int err = 0;
        bool ok = sendConfigCali(hfFd, HF_SENSOR_ACCELEROMETER, payload, 6, &err);
        mDownloadRecords.push_back({HF_SENSOR_ACCELEROMETER, "acc", 24, ok, err,
                                    "bias=" + mAccBias.loadedFrom + ", cali=" + calSrc});
    }

    // 2. GYROSCOPE (4): [gyro_bias[0..2], gyro_cali[0..2], gyro_temp[0..5]] (48 B)
    if (registered[HF_SENSOR_GYROSCOPE]) {
        std::string calSrc;
        std::vector<int32_t> gyroCali = loadStaticCali("gyro_cali", 3, &calSrc);
        int32_t payload[12] = {
                mGyroBias.values[0], mGyroBias.values[1], mGyroBias.values[2],
                gyroCali[0],         gyroCali[1],         gyroCali[2],
                mGyroTemp.values[0], mGyroTemp.values[1], mGyroTemp.values[2],
                mGyroTemp.values[3], mGyroTemp.values[4], mGyroTemp.values[5],
        };
        int err = 0;
        bool ok = sendConfigCali(hfFd, HF_SENSOR_GYROSCOPE, payload, 12, &err);
        mDownloadRecords.push_back({HF_SENSOR_GYROSCOPE, "gyro", 48, ok, err,
                                    "bias=" + mGyroBias.loadedFrom + ", cali=" + calSrc +
                                            ", temp=" + mGyroTemp.loadedFrom});
    }

    // 3. MAGNETIC_FIELD (2): [mag_bias[0..2], mag_cali[0..5], pcba] (40 B)
    mMagPcba = detectMagPcba();
    if (registered[HF_SENSOR_MAGNETIC_FIELD]) {
        std::string calSrc;
        std::vector<int32_t> magCali = loadStaticCali("mag_cali", 6, &calSrc);
        int32_t payload[10] = {
                mMagBias.values[0], mMagBias.values[1], mMagBias.values[2],
                magCali[0],         magCali[1],         magCali[2],
                magCali[3],         magCali[4],         magCali[5],
                mMagPcba,
        };
        int err = 0;
        bool ok = sendConfigCali(hfFd, HF_SENSOR_MAGNETIC_FIELD, payload, 10, &err);
        mDownloadRecords.push_back({HF_SENSOR_MAGNETIC_FIELD, "mag", 40, ok, err,
                                    "bias=" + mMagBias.loadedFrom + ", cali=" + calSrc});
    }

    // 4. LIGHT (5): packet 1 [103, cct_cali[0..3]] (20 B) + packet 2 [106, panelVal, 0, 0, 0] (20 B)
    mPanelVal = detectDisplayPanelVal(&mPanelName);
    if (registered[HF_SENSOR_LIGHT]) {
        std::string cctSrc;
        std::vector<int32_t> cctCali = loadStaticCali("cct_cali", 4, &cctSrc);
        int32_t pkt1[5] = {
                kLightCfgCctCaliMagic, cctCali[0], cctCali[1], cctCali[2], cctCali[3],
        };
        int err1 = 0;
        bool ok1 = sendConfigCali(hfFd, HF_SENSOR_LIGHT, pkt1, 5, &err1);
        mDownloadRecords.push_back({HF_SENSOR_LIGHT, "light_cct(103)", 20, ok1, err1, cctSrc});

        int32_t pkt2[5] = {kLightCfgPanelMagic, mPanelVal, 0, 0, 0};
        int err2 = 0;
        bool ok2 = sendConfigCali(hfFd, HF_SENSOR_LIGHT, pkt2, 5, &err2);
        mDownloadRecords.push_back({HF_SENSOR_LIGHT, "light_panel(106)", 20, ok2, err2,
                                    mPanelName + " -> " + std::to_string(mPanelVal)});
    }

    // 5. PROXIMITY (8): [ps_cali[0..2]] (12 B)
    if (registered[HF_SENSOR_PROXIMITY]) {
        std::string psSrc;
        std::vector<int32_t> psCali = loadStaticCali("ps_cali", 3, &psSrc);
        int32_t payload[3] = {psCali[0], psCali[1], psCali[2]};
        int err = 0;
        bool ok = sendConfigCali(hfFd, HF_SENSOR_PROXIMITY, payload, 3, &err);
        mDownloadRecords.push_back({HF_SENSOR_PROXIMITY, "proximity", 12, ok, err, psSrc});
    }

    // 6. SAR (57, if present): [sar_cali[0..3]] (16 B)
    if (registered[HF_SENSOR_SAR]) {
        std::string sarSrc;
        std::vector<int32_t> sarCali = loadStaticCali("sar_cali", 4, &sarSrc);
        int32_t payload[4] = {sarCali[0], sarCali[1], sarCali[2], sarCali[3]};
        int err = 0;
        bool ok = sendConfigCali(hfFd, HF_SENSOR_SAR, payload, 4, &err);
        mDownloadRecords.push_back({HF_SENSOR_SAR, "sar", 16, ok, err, sarSrc});
    }

    // Subscribe to runtime BIAS / TEMP / CALI events on hfFd.
    for (uint8_t hw : {HF_SENSOR_ACCELEROMETER, HF_SENSOR_GYROSCOPE, HF_SENSOR_MAGNETIC_FIELD}) {
        if (registered[hw]) {
            enableCaliSubscription(hfFd, HF_MANAGER_REQUEST_BIAS_DATA, hw);
        }
    }
    if (registered[HF_SENSOR_GYROSCOPE]) {
        enableCaliSubscription(hfFd, HF_MANAGER_REQUEST_TEMP_DATA, HF_SENSOR_GYROSCOPE);
    }
    for (uint8_t hw : {HF_SENSOR_ACCELEROMETER, HF_SENSOR_GYROSCOPE, HF_SENSOR_MAGNETIC_FIELD,
                       HF_SENSOR_PROXIMITY, HF_SENSOR_LIGHT, HF_SENSOR_SAR}) {
        if (registered[hw]) {
            enableCaliSubscription(hfFd, HF_MANAGER_REQUEST_CALI_DATA, hw);
        }
    }
}

void CalibrationManager::updateDynamicLocked(DynamicEntry* entry, const int32_t* newWords,
                                             size_t count, int64_t nowBoottimeNs) {
    bool changed = (entry->values.size() != count);
    if (!changed) {
        for (size_t i = 0; i < count; ++i) {
            if (entry->values[i] != newWords[i]) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) {
        return;
    }

    entry->values.assign(newWords, newWords + count);
    entry->dirty = true;
    entry->updateCount++;

    if (entry->lastSavedNs == 0 ||
        (nowBoottimeNs - entry->lastSavedNs) >= kDynamicPersistIntervalNs) {
        flushEntryLocked(entry, nowBoottimeNs);
    }
}

void CalibrationManager::flushEntryLocked(DynamicEntry* entry, int64_t nowBoottimeNs) {
    if (!entry->dirty || entry->values.empty()) {
        return;
    }
    if (saveJsonInt32ArrayAtomic(entry->key, entry->values.data(), entry->values.size())) {
        entry->dirty = false;
        entry->lastSavedNs = nowBoottimeNs;
        entry->saveCount++;
    }
}

void CalibrationManager::handleCalibrationEvent(const hf_manager_event& ev, int64_t nowBoottimeNs) {
    std::lock_guard<std::mutex> lock(mMutex);

    if (ev.action == BIAS_ACTION) {
        switch (ev.sensor_type) {
            case HF_SENSOR_ACCELEROMETER:
                updateDynamicLocked(&mAccBias, ev.word, 3, nowBoottimeNs);
                break;
            case HF_SENSOR_MAGNETIC_FIELD:
                updateDynamicLocked(&mMagBias, ev.word, 3, nowBoottimeNs);
                break;
            case HF_SENSOR_GYROSCOPE:
                updateDynamicLocked(&mGyroBias, ev.word, 3, nowBoottimeNs);
                break;
            default:
                break;
        }
        return;
    }

    if (ev.action == TEMP_ACTION) {
        if (ev.sensor_type == HF_SENSOR_GYROSCOPE) {
            updateDynamicLocked(&mGyroTemp, ev.word, 6, nowBoottimeNs);
        }
        return;
    }

    if (ev.action == CALI_ACTION) {
        switch (ev.sensor_type) {
            case HF_SENSOR_ACCELEROMETER:
                if (ev.accurancy == 0) {
                    saveJsonInt32ArrayAtomic("acc_cali", ev.word, 3);
                }
                break;
            case HF_SENSOR_GYROSCOPE:
                if (ev.accurancy == 0) {
                    saveJsonInt32ArrayAtomic("gyro_cali", ev.word, 3);
                }
                break;
            case HF_SENSOR_MAGNETIC_FIELD:
                saveJsonInt32ArrayAtomic("mag_cali", ev.word, 6);
                break;
            case HF_SENSOR_LIGHT:
                // Note: word[0] is skipped; effective coefficients are in word[1..4].
                saveJsonInt32ArrayAtomic("cct_cali", &ev.word[1], 4);
                break;
            case HF_SENSOR_PROXIMITY:
                if (ev.word[0] == 0) {
                    saveJsonInt32ArrayAtomic("ps_cali", ev.word, 3);
                    saveJsonInt32ArrayAtomic("ps_3cm_tmp", &ev.word[3], 1);
                    saveJsonInt32ArrayAtomic("ps_3cm_ct_delta", &ev.word[4], 1);
                } else if (ev.word[0] == 4) {
                    saveJsonInt32ArrayAtomic("ps_ct_tmp", &ev.word[4], 1);
                    saveJsonInt32ArrayAtomic("ps_offset_tmp", &ev.word[1], 1);
                }
                break;
            case HF_SENSOR_SAR:
                if (ev.word[0] == 0x48) {
                    saveJsonInt32ArrayAtomic("sar_cali", ev.word, 4);
                }
                break;
            default:
                break;
        }
    }
}

void CalibrationManager::flushDirtyForHwSensor(uint8_t hwType, int64_t nowBoottimeNs) {
    std::lock_guard<std::mutex> lock(mMutex);
    for (DynamicEntry* entry : {&mAccBias, &mGyroBias, &mMagBias, &mGyroTemp}) {
        if (entry->hwType == hwType && entry->dirty) {
            flushEntryLocked(entry, nowBoottimeNs);
        }
    }
}

void CalibrationManager::flushAllDirty(int64_t nowBoottimeNs) {
    std::lock_guard<std::mutex> lock(mMutex);
    for (DynamicEntry* entry : {&mAccBias, &mGyroBias, &mMagBias, &mGyroTemp}) {
        flushEntryLocked(entry, nowBoottimeNs);
    }
}

void CalibrationManager::dump(std::ostringstream& os) const {
    std::lock_guard<std::mutex> lock(mMutex);
    os << "  Calibration state:\n";
    os << "    mag pcba=" << mMagPcba << ", display panel='" << mPanelName
       << "' (panel_val=" << mPanelVal << ")\n";
    for (const auto& rec : mDownloadRecords) {
        os << "    CONFIG_CALI hw=" << static_cast<unsigned>(rec.hwType) << " (" << rec.label
           << ", " << static_cast<unsigned>(rec.length) << "B): " << (rec.ok ? "OK" : "FAIL")
           << " [src: " << rec.source << "]\n";
    }
    for (const DynamicEntry* e : {&mAccBias, &mGyroBias, &mMagBias, &mGyroTemp}) {
        os << "    dynamic " << e->key << ": updates=" << e->updateCount
           << " saves=" << e->saveCount << " dirty=" << (e->dirty ? "yes" : "no")
           << " src=" << e->loadedFrom << " vals=[";
        for (size_t i = 0; i < e->values.size(); ++i) {
            if (i > 0) os << ", ";
            os << e->values[i];
        }
        os << "]\n";
    }
}

}  // namespace android::hardware::sensors::V2_0::subhal::implementation
