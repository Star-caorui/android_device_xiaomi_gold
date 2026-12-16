/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <linux/ioctl.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdint>

namespace android::hardware::sensors::V2_0::subhal::implementation {

enum HfSensorType : uint8_t {
    HF_SENSOR_INVALID = 0,
    HF_SENSOR_ACCELEROMETER = 1,
    HF_SENSOR_MAGNETIC_FIELD = 2,
    HF_SENSOR_ORIENTATION = 3,
    HF_SENSOR_GYROSCOPE = 4,
    HF_SENSOR_LIGHT = 5,
    HF_SENSOR_PRESSURE = 6,
    HF_SENSOR_TEMPERATURE = 7,
    HF_SENSOR_PROXIMITY = 8,
    HF_SENSOR_GRAVITY = 9,
    HF_SENSOR_LINEAR_ACCELERATION = 10,
    HF_SENSOR_ROTATION_VECTOR = 11,
    HF_SENSOR_RELATIVE_HUMIDITY = 12,
    HF_SENSOR_AMBIENT_TEMPERATURE = 13,
    HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED = 14,
    HF_SENSOR_GAME_ROTATION_VECTOR = 15,
    HF_SENSOR_GYROSCOPE_UNCALIBRATED = 16,
    HF_SENSOR_SIGNIFICANT_MOTION = 17,
    HF_SENSOR_STEP_DETECTOR = 18,
    HF_SENSOR_STEP_COUNTER = 19,
    HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR = 20,
    HF_SENSOR_HEART_RATE = 21,
    HF_SENSOR_TILT_DETECTOR = 22,
    HF_SENSOR_WAKE_GESTURE = 23,
    HF_SENSOR_GLANCE_GESTURE = 24,
    HF_SENSOR_PICK_UP_GESTURE = 25,
    HF_SENSOR_WRIST_TILT_GESTURE = 26,
    HF_SENSOR_DEVICE_ORIENTATION = 27,
    HF_SENSOR_POSE_6DOF = 28,
    HF_SENSOR_STATIONARY_DETECT = 29,
    HF_SENSOR_MOTION_DETECT = 30,
    HF_SENSOR_HEART_BEAT = 31,
    HF_SENSOR_DYNAMIC_SENSOR_META = 32,
    HF_SENSOR_ADDITIONAL_INFO = 33,
    HF_SENSOR_LOW_LATENCY_OFFBODY_DETECT = 34,
    HF_SENSOR_ACCELEROMETER_UNCALIBRATED = 35,

    HF_SENSOR_MTK_PRIVATE_BASE = 55,
    HF_SENSOR_RGBW = 55,
    HF_SENSOR_GYRO_TEMPERATURE = 56,
    HF_SENSOR_SAR = 57,
    HF_SENSOR_OIS = 58,
    HF_SENSOR_FLICKER = 63,
    HF_SENSOR_GYRO_SECONDARY = 64,

    // Xiaomi gold SCP sensor IDs
    HF_SENSOR_PS_FACTORY_STRM = 76,
    HF_SENSOR_ALS_FACTORY_STRM = 77,
    HF_SENSOR_AOD = 80,
    HF_SENSOR_SAR_ALGO = 85,
    HF_SENSOR_SAR_ALGO_1 = 86,
    HF_SENSOR_SAR_ALGO_2 = 87,
    HF_SENSOR_FRONT_CCT_FACTORY_STRM = 92,
    HF_SENSOR_FLICKER_REAR = 95,
    HF_SENSOR_RGBW_REAR = 96,
    HF_SENSOR_MAX = 97,
};

// Virtual handle for the wake-up variant of STEP_DETECTOR (matches stock handle 218).
constexpr int32_t kHandleStepDetectorWakeup = 218;

// Xiaomi OEM sensor types exposed to Android framework.
constexpr int32_t kXiaomiSensorTypePsFactoryStrm = 33171005;
constexpr int32_t kXiaomiSensorTypeAlsFactoryStrm = 33171007;
constexpr int32_t kXiaomiSensorTypeSar = 33171015;
constexpr int32_t kXiaomiSensorTypeSarAlgo = 33171028;
constexpr int32_t kXiaomiSensorTypeAod = 33171029;
constexpr int32_t kXiaomiSensorTypeSarAlgo1 = 33171059;
constexpr int32_t kXiaomiSensorTypeFrontCctFactoryStrm = 33171089;
constexpr int32_t kXiaomiSensorTypeSarAlgo2 = 33171109;

enum HfCmdAction : uint8_t {
    HF_MANAGER_SENSOR_DISABLE = 0,
    HF_MANAGER_SENSOR_ENABLE = 1,
    HF_MANAGER_SENSOR_FLUSH = 2,
    HF_MANAGER_SENSOR_ENABLE_CALI = 3,
    HF_MANAGER_SENSOR_CONFIG_CALI = 4,
    HF_MANAGER_SENSOR_SELFTEST = 5,
    HF_MANAGER_SENSOR_RAWDATA = 6,
    HF_MANAGER_SENSOR_MAX_ACTION = 7,
};

enum HfEventAction : uint8_t {
    DATA_ACTION = 0,
    FLUSH_ACTION = 1,
    BIAS_ACTION = 2,
    CALI_ACTION = 3,
    TEMP_ACTION = 4,
    TEST_ACTION = 5,
    RAW_ACTION = 6,
    MAX_ACTION = 7,
};

struct __attribute__((packed, aligned(4))) hf_manager_batch {
    int64_t delay;
    int64_t latency;
};

struct __attribute__((packed, aligned(4))) hf_manager_cmd {
    uint8_t sensor_type;
    uint8_t action : 4;
    uint8_t down_sample : 1;
    uint8_t reserve : 3;
    uint8_t length;
    uint8_t padding[1];
    int8_t data[48] __attribute__((aligned(4)));
};

struct __attribute__((packed, aligned(4))) hf_manager_event {
    int64_t timestamp;
    uint8_t sensor_type;
    uint8_t accurancy;
    uint8_t action;
    uint8_t padding[1];
    union {
        int32_t word[16];
        int8_t byte[64];
    };
};

struct __attribute__((packed, aligned(4))) hf_sensor_info {
    uint8_t sensor_type;
    uint8_t padding[3];
    uint32_t gain;
    char name[16];
    char vendor[16];
};

struct __attribute__((packed, aligned(4))) hf_custom_cmd {
    uint8_t command;
    uint8_t tx_len;
    uint8_t rx_len;
    uint8_t padding[1];
    union {
        int32_t data[15];
        int32_t word[15];
        int8_t byte[60];
    };
};

struct __attribute__((packed, aligned(4))) hf_common_packet {
    uint8_t sensor_type;
    uint8_t padding[3];
    bool status;
};

struct __attribute__((packed, aligned(4))) hf_info_packet {
    uint8_t sensor_type;
    uint8_t padding[3];
    hf_sensor_info info;
};

struct __attribute__((packed, aligned(4))) hf_cust_packet {
    uint8_t sensor_type;
    uint8_t padding[3];
    hf_custom_cmd cust_cmd;
};

static_assert(sizeof(hf_manager_batch) == 16, "hf_manager_batch size mismatch");
static_assert(sizeof(hf_manager_cmd) == 52, "hf_manager_cmd size mismatch");
static_assert(offsetof(hf_manager_cmd, data) == 4, "hf_manager_cmd data offset mismatch");
static_assert(sizeof(hf_manager_event) == 76, "hf_manager_event size mismatch");
static_assert(offsetof(hf_manager_event, word) == 12, "hf_manager_event word offset mismatch");
static_assert(sizeof(hf_sensor_info) == 40, "hf_sensor_info size mismatch");
static_assert(sizeof(hf_common_packet) == 8, "hf_common_packet size mismatch");
static_assert(sizeof(hf_info_packet) == 44, "hf_info_packet size mismatch");
static_assert(sizeof(hf_cust_packet) == 68, "hf_cust_packet size mismatch");

#define HF_MANAGER_REQUEST_REGISTER_STATUS _IOWR('a', 1, hf_common_packet)
#define HF_MANAGER_REQUEST_BIAS_DATA       _IOW('a', 2, hf_common_packet)
#define HF_MANAGER_REQUEST_CALI_DATA       _IOW('a', 3, hf_common_packet)
#define HF_MANAGER_REQUEST_TEMP_DATA       _IOW('a', 4, hf_common_packet)
#define HF_MANAGER_REQUEST_TEST_DATA       _IOW('a', 5, hf_common_packet)
#define HF_MANAGER_REQUEST_SENSOR_INFO     _IOWR('a', 6, hf_info_packet)
#define HF_MANAGER_REQUEST_CUST_DATA       _IOWR('a', 7, hf_cust_packet)
#define HF_MANAGER_REQUEST_READY_STATUS    _IOWR('a', 8, hf_common_packet)
// NOTE: HF_MANAGER_REQUEST_DEBUG_INFO (_IOWR('a', 9, ...)) MUST NEVER BE CALLED:
// mtk_nanohub leaves hf_device::debug == nullptr and hf_manager_debug dereferences it.

static_assert(HF_MANAGER_REQUEST_REGISTER_STATUS == 0xc0086101UL, "REGISTER_STATUS ioctl mismatch");
static_assert(HF_MANAGER_REQUEST_BIAS_DATA == 0x40086102UL, "BIAS_DATA ioctl mismatch");
static_assert(HF_MANAGER_REQUEST_SENSOR_INFO == 0xc02c6106UL, "SENSOR_INFO ioctl mismatch");
static_assert(HF_MANAGER_REQUEST_READY_STATUS == 0xc0086108UL, "READY_STATUS ioctl mismatch");

// Helper for writing 52-byte commands to /dev/hf_manager.
// Kernel hf_manager_write returns 0 on success (NOT sizeof(hf_manager_cmd) == 52).
inline bool isHfWriteSuccess(ssize_t ret) {
    return ret == 0 || ret == static_cast<ssize_t>(sizeof(hf_manager_cmd));
}

}  // namespace android::hardware::sensors::V2_0::subhal::implementation
