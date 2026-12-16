/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "hf_manager_io.h"

#include <android/hardware/sensors/1.0/types.h>

#include <climits>
#include <cstdint>
#include <string>
#include <vector>

namespace android::hardware::sensors::V2_0::subhal::implementation {

using ::android::hardware::sensors::V1_0::SensorFlagBits;
using ::android::hardware::sensors::V1_0::SensorInfo;
using ::android::hardware::sensors::V1_0::SensorType;

struct ProbedHwSensor {
    bool registered = false;
    uint32_t gain = 1;
    std::string name;
    std::string vendor;
};

enum class DerivedKind : uint8_t {
    NONE = 0,
    UNCALIBRATED_FROM_BASE = 1,
    WAKE_STEP_DETECTOR = 2,
};

struct LogicalSensor {
    SensorInfo info{};
    uint8_t hwType = 0;
    DerivedKind derived = DerivedKind::NONE;
    int64_t defaultDelayNs = 200000000LL;
    bool enabled = false;
    int64_t samplingPeriodNs = 200000000LL;
    int64_t maxReportLatencyNs = 0;
    int64_t lastTimestampNs = INT64_MIN;
};

inline uint32_t flagBits(SensorFlagBits bits) {
    return static_cast<uint32_t>(bits);
}

inline SensorFlagBits extractReportingMode(uint32_t flags) {
    return static_cast<SensorFlagBits>(flags & flagBits(SensorFlagBits::MASK_REPORTING_MODE));
}

inline bool isWakeUpFlags(uint32_t flags) {
    return (flags & flagBits(SensorFlagBits::WAKE_UP)) != 0;
}

inline bool isOneShotFlags(uint32_t flags) {
    return extractReportingMode(flags) == SensorFlagBits::ONE_SHOT_MODE;
}

inline bool isContinuousFlags(uint32_t flags) {
    return extractReportingMode(flags) == SensorFlagBits::CONTINUOUS_MODE;
}

// Probes 1..HF_SENSOR_MAX-1 on /dev/hf_manager using REGISTER_STATUS and SENSOR_INFO ioctls.
void probeKernelSensors(int hfFd, ProbedHwSensor outProbed[HF_SENSOR_MAX]);

// Builds the exposed SensorInfo + LogicalSensor list based on probed kernel sensors.
std::vector<LogicalSensor> buildSensorCatalog(const ProbedHwSensor probed[HF_SENSOR_MAX]);

}  // namespace android::hardware::sensors::V2_0::subhal::implementation
