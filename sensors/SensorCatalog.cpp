/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "SensorCatalog.h"

#include <log/log.h>

#include <sys/ioctl.h>

#include <cerrno>
#include <cstring>

namespace android::hardware::sensors::V2_0::subhal::implementation {

namespace {

constexpr const char* kPermActivityRecognition = "android.permission.ACTIVITY_RECOGNITION";

struct ChipVendorMap {
    const char* chipName;
    const char* vendor;
};

// Inlined physical sensor vendor lookup replacing proprietary libsensor_custom.so.
constexpr ChipVendorMap kChipVendors[] = {
        {"lsm6dso_acc", "STMicroelectronics"},
        {"lsm6dso_gyro", "STMicroelectronics"},
        {"bmi320_acc", "BOSCH"},
        {"bmi320_gyro", "BOSCH"},
        {"qmc6308", "QST"},
        {"mmc5603", "Memsic"},
        {"tcs3701_l", "AMS"},
        {"tcs3701_r", "AMS"},
        {"tcs3701_p", "AMS"},
        {"sx937x", "Semtech"},
        {"akm09918", "AKM"},
        {"bmp380", "BOSCH"},
};

const char* lookupChipVendor(const std::string& chipName, const char* fallbackVendor) {
    for (const auto& entry : kChipVendors) {
        if (chipName == entry.chipName) {
            return entry.vendor;
        }
    }
    return fallbackVendor;
}

std::string sanitizeFixedString(const char* raw, size_t maxLen) {
    const size_t len = strnlen(raw, maxLen);
    return std::string(raw, len);
}

LogicalSensor makeEntry(int32_t handle, uint8_t hwType, int32_t type, const char* name,
                        const char* vendor, float maxRange, float resolution, float power,
                        int32_t minDelayUs, int32_t maxDelayUs, uint32_t fifoRes, uint32_t fifoMax,
                        const char* stringType, const char* permission, uint32_t flags,
                        DerivedKind derived = DerivedKind::NONE,
                        int64_t defaultDelayNs = 0) {
    LogicalSensor s{};
    s.info.sensorHandle = handle;
    s.info.name = name;
    s.info.vendor = vendor;
    s.info.version = 1;
    s.info.type = static_cast<SensorType>(type);
    s.info.typeAsString = stringType;
    s.info.maxRange = maxRange;
    s.info.resolution = resolution;
    s.info.power = power;
    s.info.minDelay = minDelayUs;
    s.info.fifoReservedEventCount = fifoRes;
    s.info.fifoMaxEventCount = fifoMax;
    s.info.requiredPermission = permission;
    s.info.maxDelay = maxDelayUs;
    s.info.flags = flags;

    s.hwType = hwType;
    s.derived = derived;
    if (defaultDelayNs > 0) {
        s.defaultDelayNs = defaultDelayNs;
    } else if (minDelayUs > 0) {
        s.defaultDelayNs = static_cast<int64_t>(minDelayUs) * 1000LL;
    } else {
        s.defaultDelayNs = 0;
    }
    s.samplingPeriodNs = s.defaultDelayNs;
    return s;
}

void applyPhysicalChipInfo(LogicalSensor* s, const ProbedHwSensor& hw) {
    if (!hw.name.empty()) {
        s->info.name = hw.name;
        s->info.vendor = lookupChipVendor(hw.name, s->info.vendor.c_str());
    }
}

}  // namespace

void probeKernelSensors(int hfFd, ProbedHwSensor outProbed[HF_SENSOR_MAX]) {
    for (size_t i = 0; i < HF_SENSOR_MAX; ++i) {
        outProbed[i] = ProbedHwSensor{};
    }
    if (hfFd < 0) {
        return;
    }

    size_t count = 0;
    for (uint8_t type = 1; type < HF_SENSOR_MAX; ++type) {
        hf_common_packet regPkt{};
        regPkt.sensor_type = type;
        if (TEMP_FAILURE_RETRY(ioctl(hfFd, HF_MANAGER_REQUEST_REGISTER_STATUS, &regPkt)) < 0 ||
            !regPkt.status) {
            continue;
        }

        ProbedHwSensor& dst = outProbed[type];
        dst.registered = true;
        dst.gain = 1;

        hf_info_packet infoPkt{};
        infoPkt.sensor_type = type;
        if (TEMP_FAILURE_RETRY(ioctl(hfFd, HF_MANAGER_REQUEST_SENSOR_INFO, &infoPkt)) == 0) {
            dst.gain = (infoPkt.info.gain > 0) ? infoPkt.info.gain : 1;
            dst.name = sanitizeFixedString(infoPkt.info.name, sizeof(infoPkt.info.name));
            dst.vendor = sanitizeFixedString(infoPkt.info.vendor, sizeof(infoPkt.info.vendor));
        } else {
            ALOGW("SENSOR_INFO failed for registered hwType=%u: %s", type, strerror(errno));
        }
        ++count;
    }
    ALOGI("Probed %zu registered sensors from /dev/hf_manager", count);
}

std::vector<LogicalSensor> buildSensorCatalog(const ProbedHwSensor probed[HF_SENSOR_MAX]) {
    std::vector<LogicalSensor> list;
    list.reserve(30);

    const uint32_t kCont = flagBits(SensorFlagBits::CONTINUOUS_MODE);
    const uint32_t kOnChange = flagBits(SensorFlagBits::ON_CHANGE_MODE);
    const uint32_t kOneShotWake =
            flagBits(SensorFlagBits::ONE_SHOT_MODE) | flagBits(SensorFlagBits::WAKE_UP);
    const uint32_t kSpecial = flagBits(SensorFlagBits::SPECIAL_REPORTING_MODE);
    const uint32_t kSpecialWake =
            flagBits(SensorFlagBits::SPECIAL_REPORTING_MODE) | flagBits(SensorFlagBits::WAKE_UP);
    const uint32_t kOnChangeWake =
            flagBits(SensorFlagBits::ON_CHANGE_MODE) | flagBits(SensorFlagBits::WAKE_UP);

    const bool hasAcc = probed[HF_SENSOR_ACCELEROMETER].registered;
    const bool hasMag = probed[HF_SENSOR_MAGNETIC_FIELD].registered;
    const bool hasGyro = probed[HF_SENSOR_GYROSCOPE].registered &&
                         probed[HF_SENSOR_GYROSCOPE].name != "virtual_gyro";
    const bool hasSar = probed[HF_SENSOR_SAR].registered;

    // 1. ACCELEROMETER
    if (hasAcc) {
        auto s = makeEntry(HF_SENSOR_ACCELEROMETER, HF_SENSOR_ACCELEROMETER,
                           static_cast<int32_t>(SensorType::ACCELEROMETER), "ACCELEROMETER", "MTK",
                           78.4532f, 0.0012f, 0.0f, 2500, 80000, 3000, 4500,
                           "android.sensor.accelerometer", "", kCont, DerivedKind::NONE,
                           20000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_ACCELEROMETER]);
        list.push_back(std::move(s));
    }

    // 2. MAGNETIC_FIELD
    if (hasMag) {
        auto s = makeEntry(HF_SENSOR_MAGNETIC_FIELD, HF_SENSOR_MAGNETIC_FIELD,
                           static_cast<int32_t>(SensorType::MAGNETIC_FIELD), "MAGNETOMETER", "MTK",
                           4912.0f, 0.15f, 0.0f, 10000, 200000, 600, 4500,
                           "android.sensor.magnetic_field", "", kCont, DerivedKind::NONE,
                           20000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_MAGNETIC_FIELD]);
        list.push_back(std::move(s));
    }

    // 3. ORIENTATION
    if (probed[HF_SENSOR_ORIENTATION].registered && hasAcc && hasMag) {
        list.push_back(makeEntry(HF_SENSOR_ORIENTATION, HF_SENSOR_ORIENTATION,
                                 static_cast<int32_t>(SensorType::ORIENTATION), "ORIENTATION",
                                 "MTK", 360.0f, 0.00390625f, 0.0f, 5000, 20000, 0, 0,
                                 "android.sensor.orientation", "", kCont, DerivedKind::NONE,
                                 20000000LL));
    }

    // 4. GYROSCOPE
    if (probed[HF_SENSOR_GYROSCOPE].registered) {
        auto s = makeEntry(HF_SENSOR_GYROSCOPE, HF_SENSOR_GYROSCOPE,
                           static_cast<int32_t>(SensorType::GYROSCOPE), "GYROSCOPE", "MTK",
                           34.9066f, 0.0011f, 0.0f, 2500, 80000, 3000, 4500,
                           "android.sensor.gyroscope", "", kCont, DerivedKind::NONE, 20000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_GYROSCOPE]);
        list.push_back(std::move(s));
    }

    // 5. LIGHT
    if (probed[HF_SENSOR_LIGHT].registered) {
        auto s = makeEntry(HF_SENSOR_LIGHT, HF_SENSOR_LIGHT,
                           static_cast<int32_t>(SensorType::LIGHT), "LIGHT", "MTK", 65535.0f, 1.0f,
                           0.0f, 0, 1000000, 0, 0, "android.sensor.light", "", kOnChange,
                           DerivedKind::NONE, 200000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_LIGHT]);
        list.push_back(std::move(s));
    }

    // 6. PRESSURE (dynamically exposed only if hardware is present)
    if (probed[HF_SENSOR_PRESSURE].registered) {
        auto s = makeEntry(HF_SENSOR_PRESSURE, HF_SENSOR_PRESSURE,
                           static_cast<int32_t>(SensorType::PRESSURE), "PRESSURE", "MTK", 1100.0f,
                           0.0016f, 0.0f, 10000, 200000, 0, 0, "android.sensor.pressure", "",
                           kCont, DerivedKind::NONE, 20000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_PRESSURE]);
        list.push_back(std::move(s));
    }

    // 77. Xiaomi ALS factory stream (5-channel raw TCS3701 data consumed by citsensor-service CWB)
    if (probed[HF_SENSOR_ALS_FACTORY_STRM].registered) {
        list.push_back(makeEntry(HF_SENSOR_ALS_FACTORY_STRM, HF_SENSOR_ALS_FACTORY_STRM,
                                 kXiaomiSensorTypeAlsFactoryStrm, "als_factory_str", "xiaomi",
                                 65535.0f, 1.0f, 0.0f, 10000, 1000000, 0, 0,
                                 "xiaomi.sensor.als_factory_strm", "", kOnChange,
                                 DerivedKind::NONE, 200000000LL));
    }

    // 92. Xiaomi front CCT factory stream
    if (probed[HF_SENSOR_FRONT_CCT_FACTORY_STRM].registered) {
        list.push_back(makeEntry(HF_SENSOR_FRONT_CCT_FACTORY_STRM, HF_SENSOR_FRONT_CCT_FACTORY_STRM,
                                 kXiaomiSensorTypeFrontCctFactoryStrm, "cct_factory_str", "xiaomi",
                                 65535.0f, 1.0f, 1.0f, 10000, 1000000, 0, 0,
                                 "xiaomi.sensor.front_cct_factory_strm", "", kOnChange,
                                 DerivedKind::NONE, 200000000LL));
    }

    // 76. Xiaomi proximity factory stream
    if (probed[HF_SENSOR_PS_FACTORY_STRM].registered) {
        list.push_back(makeEntry(HF_SENSOR_PS_FACTORY_STRM, HF_SENSOR_PS_FACTORY_STRM,
                                 kXiaomiSensorTypePsFactoryStrm, "prox_factory_strm", "xiaomi",
                                 255.0f, 1.0f, 1.0f, 10000, 1000000, 0, 0,
                                 "xiaomi.sensor.ps_factory_strm", "", kCont, DerivedKind::NONE,
                                 200000000LL));
    }

    // 85..87. Xiaomi SAR algo sensors: only expose if physical SAR (57) is present.
    if (hasSar) {
        if (probed[HF_SENSOR_SAR_ALGO].registered) {
            list.push_back(makeEntry(HF_SENSOR_SAR_ALGO, HF_SENSOR_SAR_ALGO,
                                     kXiaomiSensorTypeSarAlgo, "sar_algo", "xiaomi", 1.0f, 1.0f,
                                     0.0f, 10000, 1000000, 0, 0, "xiaomi.sensor.sar_algo", "",
                                     kOnChangeWake, DerivedKind::NONE, 200000000LL));
        }
        if (probed[HF_SENSOR_SAR_ALGO_1].registered) {
            list.push_back(makeEntry(HF_SENSOR_SAR_ALGO_1, HF_SENSOR_SAR_ALGO_1,
                                     kXiaomiSensorTypeSarAlgo1, "sar_algo_1", "xiaomi", 1.0f, 1.0f,
                                     0.0f, 10000, 1000000, 0, 0, "xiaomi.sensor.sar_algo_1", "",
                                     kOnChangeWake, DerivedKind::NONE, 200000000LL));
        }
        if (probed[HF_SENSOR_SAR_ALGO_2].registered) {
            list.push_back(makeEntry(HF_SENSOR_SAR_ALGO_2, HF_SENSOR_SAR_ALGO_2,
                                     kXiaomiSensorTypeSarAlgo2, "sar_algo_2", "xiaomi", 1.0f, 1.0f,
                                     0.0f, 10000, 1000000, 0, 0, "xiaomi.sensor.sar_algo_2", "",
                                     kOnChangeWake, DerivedKind::NONE, 200000000LL));
        }
    }

    // 80. Xiaomi AOD low-power brightness sensor (used by SystemUIOverlayGold Doze brightness)
    if (probed[HF_SENSOR_AOD].registered) {
        list.push_back(makeEntry(HF_SENSOR_AOD, HF_SENSOR_AOD, kXiaomiSensorTypeAod, "Aod  Wakeup",
                                 "xiaomi", 255.0f, 1.0f, 1.0f, 10000, 1000000, 0, 0,
                                 "xiaomi.sensor.aod", "", kSpecialWake, DerivedKind::NONE,
                                 10000000LL));
    }

    // 8. PROXIMITY
    if (probed[HF_SENSOR_PROXIMITY].registered) {
        auto s = makeEntry(HF_SENSOR_PROXIMITY, HF_SENSOR_PROXIMITY,
                           static_cast<int32_t>(SensorType::PROXIMITY), "PROXIMITY", "MTK", 5.0f,
                           1.0f, 0.0f, 0, 1000000, 100, 4500, "android.sensor.proximity", "",
                           kOnChangeWake, DerivedKind::NONE, 200000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_PROXIMITY]);
        list.push_back(std::move(s));
    }

    // 9. GRAVITY
    if (probed[HF_SENSOR_GRAVITY].registered && hasAcc && hasGyro) {
        list.push_back(makeEntry(HF_SENSOR_GRAVITY, HF_SENSOR_GRAVITY,
                                 static_cast<int32_t>(SensorType::GRAVITY), "GRAVITY", "MTK",
                                 39.2266f, 0.0012f, 0.0f, 5000, 20000, 0, 0,
                                 "android.sensor.gravity", "", kCont, DerivedKind::NONE,
                                 20000000LL));
    }

    // 10. LINEAR_ACCELERATION
    if (probed[HF_SENSOR_LINEAR_ACCELERATION].registered && hasAcc && hasGyro) {
        list.push_back(makeEntry(HF_SENSOR_LINEAR_ACCELERATION, HF_SENSOR_LINEAR_ACCELERATION,
                                 static_cast<int32_t>(SensorType::LINEAR_ACCELERATION),
                                 "LINEARACCEL", "MTK", 39.2266f, 0.0012f, 0.0f, 5000, 20000, 0, 0,
                                 "android.sensor.linear_acceleration", "", kCont,
                                 DerivedKind::NONE, 20000000LL));
    }

    // 11. ROTATION_VECTOR
    if (probed[HF_SENSOR_ROTATION_VECTOR].registered && hasAcc && hasGyro) {
        list.push_back(makeEntry(HF_SENSOR_ROTATION_VECTOR, HF_SENSOR_ROTATION_VECTOR,
                                 static_cast<int32_t>(SensorType::ROTATION_VECTOR),
                                 "ROTATION_VECTOR", "MTK", 1.0f, 5.96046e-08f, 0.0f, 5000, 20000,
                                 300, 4500, "android.sensor.rotation_vector", "", kCont,
                                 DerivedKind::NONE, 20000000LL));
    }

    // 14. MAGNETIC_FIELD_UNCALIBRATED (direct if kernel provides 14, else derived from 2)
    if (probed[HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED].registered) {
        list.push_back(makeEntry(
                HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED, HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED,
                static_cast<int32_t>(SensorType::MAGNETIC_FIELD_UNCALIBRATED), "UNCALI_MAG", "MTK",
                4912.0f, 0.15f, 0.0f, 20000, 200000, 600, 4500,
                "android.sensor.magnetic_field_uncalibrated", "", kCont, DerivedKind::NONE,
                20000000LL));
    } else if (hasMag) {
        list.push_back(makeEntry(
                HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED, HF_SENSOR_MAGNETIC_FIELD,
                static_cast<int32_t>(SensorType::MAGNETIC_FIELD_UNCALIBRATED), "UNCALI_MAG", "MTK",
                4912.0f, 0.15f, 0.0f, 20000, 200000, 600, 4500,
                "android.sensor.magnetic_field_uncalibrated", "", kCont,
                DerivedKind::UNCALIBRATED_FROM_BASE, 20000000LL));
    }

    // 15. GAME_ROTATION_VECTOR
    if (probed[HF_SENSOR_GAME_ROTATION_VECTOR].registered && hasAcc && hasGyro) {
        list.push_back(makeEntry(HF_SENSOR_GAME_ROTATION_VECTOR, HF_SENSOR_GAME_ROTATION_VECTOR,
                                 static_cast<int32_t>(SensorType::GAME_ROTATION_VECTOR),
                                 "GAME_ROTATION_VECTOR", "MTK", 1.0f, 5.96046e-08f, 0.0f, 5000,
                                 20000, 300, 4500, "android.sensor.game_rotation_vector", "", kCont,
                                 DerivedKind::NONE, 20000000LL));
    }

    // 16. GYROSCOPE_UNCALIBRATED (direct if kernel provides 16, else derived from 4)
    if (probed[HF_SENSOR_GYROSCOPE_UNCALIBRATED].registered) {
        list.push_back(makeEntry(
                HF_SENSOR_GYROSCOPE_UNCALIBRATED, HF_SENSOR_GYROSCOPE_UNCALIBRATED,
                static_cast<int32_t>(SensorType::GYROSCOPE_UNCALIBRATED), "UNCALI_GYRO", "MTK",
                34.9066f, 0.0011f, 0.0f, 2500, 80000, 3000, 4500,
                "android.sensor.gyroscope_uncalibrated", "", kCont, DerivedKind::NONE, 20000000LL));
    } else if (probed[HF_SENSOR_GYROSCOPE].registered) {
        list.push_back(makeEntry(
                HF_SENSOR_GYROSCOPE_UNCALIBRATED, HF_SENSOR_GYROSCOPE,
                static_cast<int32_t>(SensorType::GYROSCOPE_UNCALIBRATED), "UNCALI_GYRO", "MTK",
                34.9066f, 0.0011f, 0.0f, 2500, 80000, 3000, 4500,
                "android.sensor.gyroscope_uncalibrated", "", kCont,
                DerivedKind::UNCALIBRATED_FROM_BASE, 20000000LL));
    }

    // 17. SIGNIFICANT_MOTION (one-shot wakeup)
    if (probed[HF_SENSOR_SIGNIFICANT_MOTION].registered) {
        list.push_back(makeEntry(HF_SENSOR_SIGNIFICANT_MOTION, HF_SENSOR_SIGNIFICANT_MOTION,
                                 static_cast<int32_t>(SensorType::SIGNIFICANT_MOTION),
                                 "SIGNIFICANT_MOTION", "MTK", 1.0f, 1.0f, 0.0f, -1, 0, 0, 0,
                                 "android.sensor.significant_motion", "", kOneShotWake));
    }

    // 18 & 218. STEP_DETECTOR and derived STEP_DETECTOR_WAKEUP
    if (probed[HF_SENSOR_STEP_DETECTOR].registered) {
        list.push_back(makeEntry(HF_SENSOR_STEP_DETECTOR, HF_SENSOR_STEP_DETECTOR,
                                 static_cast<int32_t>(SensorType::STEP_DETECTOR), "STEP_DETECTOR",
                                 "MTK", 1.0f, 1.0f, 0.0f, 0, 0, 100, 4500,
                                 "android.sensor.step_detector", kPermActivityRecognition,
                                 kSpecial));
        list.push_back(makeEntry(kHandleStepDetectorWakeup, HF_SENSOR_STEP_DETECTOR,
                                 static_cast<int32_t>(SensorType::STEP_DETECTOR),
                                 "STEP_DETECTOR_WAKEUP", "MTK", 1.0f, 1.0f, 0.0f, 0, 0, 100, 4500,
                                 "android.sensor.step_detector", kPermActivityRecognition,
                                 kSpecialWake, DerivedKind::WAKE_STEP_DETECTOR));
    }

    // 19. STEP_COUNTER
    if (probed[HF_SENSOR_STEP_COUNTER].registered) {
        list.push_back(makeEntry(HF_SENSOR_STEP_COUNTER, HF_SENSOR_STEP_COUNTER,
                                 static_cast<int32_t>(SensorType::STEP_COUNTER), "STEP_COUNTER",
                                 "MTK", 2147483647.0f, 1.0f, 0.0f, 0, 1000000, 0, 0,
                                 "android.sensor.step_counter", kPermActivityRecognition,
                                 kOnChange, DerivedKind::NONE, 200000000LL));
    }

    // 20. GEOMAGNETIC_ROTATION_VECTOR
    if (probed[HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR].registered && hasAcc && hasMag) {
        list.push_back(makeEntry(
                HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR, HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR,
                static_cast<int32_t>(SensorType::GEOMAGNETIC_ROTATION_VECTOR),
                "GEOMAGNETIC_ROTATION_VECTOR", "MTK", 1.0f, 5.96046e-08f, 0.0f, 5000, 20000, 0, 0,
                "android.sensor.geomagnetic_rotation_vector", "", kCont, DerivedKind::NONE,
                20000000LL));
    }

    // 22. TILT_DETECTOR
    if (probed[HF_SENSOR_TILT_DETECTOR].registered) {
        list.push_back(makeEntry(HF_SENSOR_TILT_DETECTOR, HF_SENSOR_TILT_DETECTOR,
                                 static_cast<int32_t>(SensorType::TILT_DETECTOR), "TILT_DETECTOR",
                                 "MTK", 1.0f, 1.0f, 0.0f, 0, 0, 0, 0,
                                 "android.sensor.tilt_detector", "", kSpecialWake));
    }

    // 25. PICK_UP_GESTURE (native standard Android one-shot wakeup sensor, no binary patch needed)
    if (probed[HF_SENSOR_PICK_UP_GESTURE].registered) {
        list.push_back(makeEntry(HF_SENSOR_PICK_UP_GESTURE, HF_SENSOR_PICK_UP_GESTURE,
                                 static_cast<int32_t>(SensorType::PICK_UP_GESTURE),
                                 "PICK_UP_GESTURE", "xiaomi", 1.0f, 1.0f, 1.0f, -1, 0, 0, 0,
                                 "android.sensor.pick_up_gesture", "", kOneShotWake,
                                 DerivedKind::NONE, 10000000LL));
    }

    // 27. DEVICE_ORIENTATION
    if (probed[HF_SENSOR_DEVICE_ORIENTATION].registered) {
        list.push_back(makeEntry(HF_SENSOR_DEVICE_ORIENTATION, HF_SENSOR_DEVICE_ORIENTATION,
                                 static_cast<int32_t>(SensorType::DEVICE_ORIENTATION),
                                 "DEVICE_ORIENTATION", "MTK", 3.0f, 1.0f, 0.0f, 0, 1000000, 0, 0,
                                 "android.sensor.device_orientation", "", kOnChange,
                                 DerivedKind::NONE, 200000000LL));
    }

    // 35. ACCELEROMETER_UNCALIBRATED (direct if kernel provides 35, else derived from 1)
    if (probed[HF_SENSOR_ACCELEROMETER_UNCALIBRATED].registered) {
        list.push_back(makeEntry(
                HF_SENSOR_ACCELEROMETER_UNCALIBRATED, HF_SENSOR_ACCELEROMETER_UNCALIBRATED,
                static_cast<int32_t>(SensorType::ACCELEROMETER_UNCALIBRATED), "UNCALI_ACC", "MTK",
                78.4532f, 0.0012f, 0.0f, 2500, 80000, 3000, 4500,
                "android.sensor.accelerometer_uncalibrated", "", kCont, DerivedKind::NONE,
                20000000LL));
    } else if (hasAcc) {
        list.push_back(makeEntry(
                HF_SENSOR_ACCELEROMETER_UNCALIBRATED, HF_SENSOR_ACCELEROMETER,
                static_cast<int32_t>(SensorType::ACCELEROMETER_UNCALIBRATED), "UNCALI_ACC", "MTK",
                78.4532f, 0.0012f, 0.0f, 2500, 80000, 3000, 4500,
                "android.sensor.accelerometer_uncalibrated", "", kCont,
                DerivedKind::UNCALIBRATED_FROM_BASE, 20000000LL));
    }

    // 57. SAR (only if physical SAR sensor is probed)
    if (hasSar) {
        auto s = makeEntry(HF_SENSOR_SAR, HF_SENSOR_SAR, kXiaomiSensorTypeSar, "SAR", "MTK", 1.0f,
                           1.0f, 0.0f, 10000, 1000000, 0, 0, "xiaomi.sensor.sar", "", kOnChangeWake,
                           DerivedKind::NONE, 200000000LL);
        applyPhysicalChipInfo(&s, probed[HF_SENSOR_SAR]);
        list.push_back(std::move(s));
    }

    return list;
}

}  // namespace android::hardware::sensors::V2_0::subhal::implementation
