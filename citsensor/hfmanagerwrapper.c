/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "HfManagerWrapper"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <hardware/sensors.h>
#include <log/log.h>

#define HF_EXPORT __attribute__((visibility("default")))

#define HF_MANAGER_NODE "/dev/hf_manager"
#define HF_READY_RETRIES 50
#define HF_READY_SLEEP_US 200000
#define HF_MIN_LOOPER_CAPACITY 32

/* Kernel /dev/hf_manager sensor IDs (drivers/misc/mediatek/sensor/2.0/core/hf_sensor_type.h) */
enum {
    HF_SENSOR_ACCELEROMETER = 1,
    HF_SENSOR_MAGNETIC_FIELD = 2,
    HF_SENSOR_ORIENTATION = 3,
    HF_SENSOR_GYROSCOPE = 4,
    HF_SENSOR_LIGHT = 5,
    HF_SENSOR_PRESSURE = 6,
    HF_SENSOR_PROXIMITY = 8,
    HF_SENSOR_GRAVITY = 9,
    HF_SENSOR_LINEAR_ACCELERATION = 10,
    HF_SENSOR_ROTATION_VECTOR = 11,
    HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED = 14,
    HF_SENSOR_GAME_ROTATION_VECTOR = 15,
    HF_SENSOR_GYROSCOPE_UNCALIBRATED = 16,
    HF_SENSOR_STEP_COUNTER = 19,
    HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR = 20,
    HF_SENSOR_PICK_UP_GESTURE = 25,
    HF_SENSOR_ACCELEROMETER_UNCALIBRATED = 35,
    HF_SENSOR_SAR = 57,
    HF_SENSOR_PS_FACTORY_STRM = 76,
    HF_SENSOR_ALS_FACTORY_STRM = 77,
    HF_SENSOR_AOD = 80,
    HF_SENSOR_SAR_ALGO = 85,
    HF_SENSOR_SAR_ALGO_1 = 86,
    HF_SENSOR_SAR_ALGO_2 = 87,
    HF_SENSOR_FRONT_CCT_FACTORY_STRM = 92,
    HF_SENSOR_MAX = 97,
};

/* Kernel /dev/hf_manager uAPI (drivers/misc/mediatek/sensor/2.0/core/hf_sensor_io.h) */
enum {
    HF_MANAGER_SENSOR_DISABLE = 0,
    HF_MANAGER_SENSOR_ENABLE = 1,
    HF_MANAGER_SENSOR_FLUSH = 2,
    HF_MANAGER_SENSOR_ENABLE_CALI = 3,
    HF_MANAGER_SENSOR_CONFIG_CALI = 4,
    HF_MANAGER_SENSOR_SELFTEST = 5,
    HF_MANAGER_SENSOR_RAWDATA = 6,
};

enum {
    DATA_ACTION = 0,
    FLUSH_ACTION = 1,
    BIAS_ACTION = 2,
    CALI_ACTION = 3,
    TEMP_ACTION = 4,
    TEST_ACTION = 5,
    RAW_ACTION = 6,
    MAX_ACTION = 7,
};

struct hf_manager_batch {
    int64_t delay;
    int64_t latency;
} __attribute__((packed, aligned(4)));

struct hf_manager_cmd {
    uint8_t sensor_type;
    uint8_t action : 4;
    uint8_t down_sample : 1;
    uint8_t reserve : 3;
    uint8_t length;
    uint8_t padding[1];
    int8_t data[48] __attribute__((aligned(4)));
} __attribute__((packed, aligned(4)));

struct hf_manager_event {
    int64_t timestamp;
    uint8_t sensor_type;
    uint8_t accurancy;
    uint8_t action;
    uint8_t padding[1];
    union {
        int32_t word[16];
        int8_t byte[64];
    };
} __attribute__((packed, aligned(4)));

struct sensor_info {
    uint8_t sensor_type;
    uint8_t padding[3];
    uint32_t gain;
    char name[16];
    char vendor[16];
} __attribute__((packed, aligned(4)));

struct custom_cmd {
    uint8_t command;
    uint8_t tx_len;
    uint8_t rx_len;
    uint8_t padding[1];
    union {
        int32_t data[15];
        int32_t word[15];
        int8_t byte[60];
    };
} __attribute__((packed, aligned(4)));

struct common_packet {
    uint8_t sensor_type;
    uint8_t padding[3];
    bool status;
} __attribute__((packed, aligned(4)));

struct info_packet {
    uint8_t sensor_type;
    uint8_t padding[3];
    struct sensor_info info;
} __attribute__((packed, aligned(4)));

struct cust_packet {
    uint8_t sensor_type;
    uint8_t padding[3];
    struct custom_cmd cust_cmd;
} __attribute__((packed, aligned(4)));

#define HF_MANAGER_REQUEST_REGISTER_STATUS _IOWR('a', 1, struct common_packet)
#define HF_MANAGER_REQUEST_BIAS_DATA       _IOW('a', 2, struct common_packet)
#define HF_MANAGER_REQUEST_CALI_DATA       _IOW('a', 3, struct common_packet)
#define HF_MANAGER_REQUEST_TEMP_DATA       _IOW('a', 4, struct common_packet)
#define HF_MANAGER_REQUEST_TEST_DATA       _IOW('a', 5, struct common_packet)
#define HF_MANAGER_REQUEST_SENSOR_INFO     _IOWR('a', 6, struct info_packet)
#define HF_MANAGER_REQUEST_CUST_DATA       _IOWR('a', 7, struct cust_packet)
#define HF_MANAGER_REQUEST_READY_STATUS    _IOWR('a', 8, struct common_packet)

_Static_assert(sizeof(struct hf_manager_batch) == 16, "hf_manager_batch size mismatch");
_Static_assert(sizeof(struct hf_manager_cmd) == 52, "hf_manager_cmd size mismatch");
_Static_assert(offsetof(struct hf_manager_cmd, length) == 2, "hf_manager_cmd length offset");
_Static_assert(offsetof(struct hf_manager_cmd, data) == 4, "hf_manager_cmd data offset");
_Static_assert(sizeof(struct hf_manager_event) == 76, "hf_manager_event size mismatch");
_Static_assert(offsetof(struct hf_manager_event, word) == 12, "hf_manager_event word offset");
_Static_assert(sizeof(struct sensor_info) == 40, "sensor_info size mismatch");
_Static_assert(sizeof(struct custom_cmd) == 64, "custom_cmd size mismatch");
_Static_assert(sizeof(struct common_packet) == 8, "common_packet size mismatch");
_Static_assert(sizeof(struct info_packet) == 44, "info_packet size mismatch");
_Static_assert(sizeof(struct cust_packet) == 68, "cust_packet size mismatch");

_Static_assert(HF_MANAGER_REQUEST_REGISTER_STATUS == 0xc0086101U, "REGISTER_STATUS ioctl");
_Static_assert(HF_MANAGER_REQUEST_BIAS_DATA == 0x40086102U, "BIAS_DATA ioctl");
_Static_assert(HF_MANAGER_REQUEST_CALI_DATA == 0x40086103U, "CALI_DATA ioctl");
_Static_assert(HF_MANAGER_REQUEST_TEMP_DATA == 0x40086104U, "TEMP_DATA ioctl");
_Static_assert(HF_MANAGER_REQUEST_TEST_DATA == 0x40086105U, "TEST_DATA ioctl");
_Static_assert(HF_MANAGER_REQUEST_SENSOR_INFO == 0xc02c6106U, "SENSOR_INFO ioctl");
_Static_assert(HF_MANAGER_REQUEST_CUST_DATA == 0xc0446107U, "CUST_DATA ioctl");
_Static_assert(HF_MANAGER_REQUEST_READY_STATUS == 0xc0086108U, "READY_STATUS ioctl");

_Static_assert(sizeof(sensors_event_t) == 104, "sensors_event_t size mismatch");
_Static_assert(offsetof(sensors_event_t, reserved0) == 12, "sensors_event_t reserved0 offset");
_Static_assert(offsetof(sensors_event_t, timestamp) == 16, "sensors_event_t timestamp offset");
_Static_assert(offsetof(sensors_event_t, data) == 24, "sensors_event_t data offset");
_Static_assert(offsetof(sensors_event_t, acceleration.status) == 36,
               "sensors_event_t status offset");

struct hf_manager_wrapper {
    int fd;
    uint8_t registered[HF_SENSOR_MAX];
    uint8_t enabled[HF_SENSOR_MAX];
    pthread_mutex_t lock;
};

struct hf_looper_wrapper {
    int fd;
    size_t capacity;
    uint32_t gain[HF_SENSOR_MAX];
    struct hf_manager_event *buffer;
};

static int ioctl_retry(int fd, unsigned int req, void *arg) {
    int ret;
    do {
        ret = ioctl(fd, (int)req, arg);
    } while (ret < 0 && errno == EINTR);

    if (ret < 0) {
        int err = errno;
        return err > 0 ? -err : -EIO;
    }
    return 0;
}

static int write_cmd(int fd, const struct hf_manager_cmd *cmd) {
    ssize_t ret;
    do {
        ret = write(fd, cmd, sizeof(*cmd));
    } while (ret < 0 && errno == EINTR);

    /* Kernel hf_manager_write returns 0 on success (not sizeof(*cmd)). */
    if (ret == 0 || ret == (ssize_t)sizeof(*cmd)) {
        return 0;
    }
    if (ret < 0) {
        int err = errno;
        ALOGE("write(sensor=%u, action=%u) failed: %s (%d)",
              cmd->sensor_type, cmd->action, strerror(err), err);
        return err > 0 ? -err : -EIO;
    }
    ALOGE("write(sensor=%u, action=%u) unexpected return %zd",
          cmd->sensor_type, cmd->action, ret);
    return -EIO;
}

static int validate_sensor(const struct hf_manager_wrapper *mgr, int sensor) {
    if (!mgr || sensor <= 0 || sensor >= HF_SENSOR_MAX || !mgr->registered[sensor]) {
        return -EINVAL;
    }
    if (mgr->fd < 0) {
        return -ENODEV;
    }
    return 0;
}

static void wait_for_ready(int fd) {
    for (int attempt = 1; attempt <= HF_READY_RETRIES; ++attempt) {
        struct common_packet pkt;
        memset(&pkt, 0, sizeof(pkt));
        int ret = ioctl_retry(fd, HF_MANAGER_REQUEST_READY_STATUS, &pkt);
        if (ret < 0) {
            ALOGE("READY_STATUS ioctl failed: %d", ret);
            return;
        }
        if (pkt.status) {
            return;
        }
        usleep(HF_READY_SLEEP_US);
        ALOGW("hf_manager not ready yet (attempt %d/%d)", attempt, HF_READY_RETRIES);
    }
    ALOGE("hf_manager still not ready after %d attempts", HF_READY_RETRIES);
}

static int send_enable_disable(struct hf_manager_wrapper *mgr, int sensor, uint8_t action,
                               int64_t delay_ns, int64_t latency_ns) {
    struct hf_manager_cmd cmd;
    struct hf_manager_batch batch = {
        .delay = delay_ns,
        .latency = latency_ns,
    };

    memset(&cmd, 0, sizeof(cmd));
    cmd.sensor_type = (uint8_t)sensor;
    cmd.action = action & 0x0fU;
    cmd.down_sample = 0;
    cmd.length = sizeof(batch);
    memcpy(cmd.data, &batch, sizeof(batch));

    return write_cmd(mgr->fd, &cmd);
}

static int request_operation(struct hf_manager_wrapper *mgr, int sensor, unsigned int req,
                             bool status) {
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    struct common_packet pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.sensor_type = (uint8_t)sensor;
    pkt.status = status;

    int ret = ioctl_retry(mgr->fd, req, &pkt);
    if (ret < 0) {
        ALOGE("requestOperation(sensor=%d, cmd=0x%x) failed: %d", sensor, req, ret);
    }
    return ret;
}

HF_EXPORT void *HfManagerCreate(void) {
    struct hf_manager_wrapper *mgr = calloc(1, sizeof(*mgr));
    if (!mgr) {
        return NULL;
    }
    mgr->fd = -1;
    pthread_mutex_init(&mgr->lock, NULL);

    int fd;
    do {
        fd = open(HF_MANAGER_NODE, O_RDWR | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        ALOGE("Failed to open %s: %s (%d)", HF_MANAGER_NODE, strerror(errno), errno);
        return mgr;
    }
    mgr->fd = fd;

    wait_for_ready(fd);

    for (int s = 1; s < HF_SENSOR_MAX; ++s) {
        struct common_packet pkt;
        memset(&pkt, 0, sizeof(pkt));
        pkt.sensor_type = (uint8_t)s;
        int ret = ioctl_retry(fd, HF_MANAGER_REQUEST_REGISTER_STATUS, &pkt);
        if (ret < 0) {
            if (ret == -EINVAL && s >= 95) {
                break;
            }
            ALOGE("REGISTER_STATUS(sensor=%d) failed: %d", s, ret);
            continue;
        }
        if (pkt.status) {
            mgr->registered[s] = 1;
        }
    }

    return mgr;
}

HF_EXPORT void HfManagerDestroy(void *handle) {
    struct hf_manager_wrapper *mgr = handle;
    if (!mgr) {
        return;
    }

    pthread_mutex_lock(&mgr->lock);
    if (mgr->fd >= 0) {
        for (int s = 1; s < HF_SENSOR_MAX; ++s) {
            if (mgr->enabled[s]) {
                send_enable_disable(mgr, s, HF_MANAGER_SENSOR_DISABLE, 0, 0);
                mgr->enabled[s] = 0;
            }
        }
    }
    pthread_mutex_unlock(&mgr->lock);

    if (mgr->fd >= 0) {
        close(mgr->fd);
        mgr->fd = -1;
    }
    pthread_mutex_destroy(&mgr->lock);
    free(mgr);
}

HF_EXPORT int HfManagerGetFd(void *handle) {
    struct hf_manager_wrapper *mgr = handle;
    return mgr ? mgr->fd : -1;
}

HF_EXPORT int HfManagerFindSensor(void *handle, int sensor) {
    struct hf_manager_wrapper *mgr = handle;
    if (!mgr || sensor <= 0 || sensor >= HF_SENSOR_MAX || !mgr->registered[sensor]) {
        return -EINVAL;
    }
    return sensor;
}

HF_EXPORT int HfManagerEnableSensor(void *handle, int sensor, int64_t delay_ns,
                                    int64_t latency_ns) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }
    if (delay_ns < 0 || latency_ns < 0) {
        return -EINVAL;
    }

    pthread_mutex_lock(&mgr->lock);
    mgr->enabled[sensor] = 1;
    int ret = send_enable_disable(mgr, sensor, HF_MANAGER_SENSOR_ENABLE, delay_ns, latency_ns);
    if (ret < 0) {
        mgr->enabled[sensor] = 0;
    }
    pthread_mutex_unlock(&mgr->lock);
    return ret;
}

HF_EXPORT int HfManagerDisableSensor(void *handle, int sensor) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    pthread_mutex_lock(&mgr->lock);
    mgr->enabled[sensor] = 0;
    int ret = send_enable_disable(mgr, sensor, HF_MANAGER_SENSOR_DISABLE, 0, 0);
    pthread_mutex_unlock(&mgr->lock);
    return ret;
}

HF_EXPORT int HfManagerRequestFactoryCalibration(void *handle, int sensor, bool status) {
    return request_operation(handle, sensor, HF_MANAGER_REQUEST_CALI_DATA, status);
}

HF_EXPORT int HfManagerEnableFactoryCalibration(void *handle, int sensor) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    struct hf_manager_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.sensor_type = (uint8_t)sensor;
    cmd.action = HF_MANAGER_SENSOR_ENABLE_CALI;
    return write_cmd(mgr->fd, &cmd);
}

HF_EXPORT int HfManagerEnableRawData(void *handle, int sensor) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    struct hf_manager_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.sensor_type = (uint8_t)sensor;
    cmd.action = HF_MANAGER_SENSOR_RAWDATA;
    cmd.length = 1;
    cmd.data[0] = 1;
    return write_cmd(mgr->fd, &cmd);
}

HF_EXPORT int HfManagerDisableRawData(void *handle, int sensor) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    struct hf_manager_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.sensor_type = (uint8_t)sensor;
    cmd.action = HF_MANAGER_SENSOR_RAWDATA;
    cmd.length = 1;
    cmd.data[0] = 0;
    return write_cmd(mgr->fd, &cmd);
}

HF_EXPORT int HfManagerConfigCalibration(void *handle, int sensor, void *data, size_t length) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    struct hf_manager_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    if (length > sizeof(cmd.data)) {
        return -ENOMEM;
    }
    if (length > 0 && !data) {
        return -EINVAL;
    }

    cmd.sensor_type = (uint8_t)sensor;
    cmd.action = HF_MANAGER_SENSOR_CONFIG_CALI;
    cmd.length = (uint8_t)length;
    if (length > 0) {
        memcpy(cmd.data, data, length);
    }
    return write_cmd(mgr->fd, &cmd);
}

HF_EXPORT int HfManagerRequestCustomCmd(void *handle, int sensor, struct custom_cmd *cust_cmd) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }
    if (!cust_cmd || cust_cmd->tx_len > sizeof(cust_cmd->data) ||
        cust_cmd->rx_len > sizeof(cust_cmd->data)) {
        ALOGE("requestCustomCmd invalid input: sensor=%d cust_cmd=%p", sensor, (void *)cust_cmd);
        return -EINVAL;
    }

    struct cust_packet pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.sensor_type = (uint8_t)sensor;
    pkt.cust_cmd = *cust_cmd;

    int ret = ioctl_retry(mgr->fd, HF_MANAGER_REQUEST_CUST_DATA, &pkt);
    if (ret < 0) {
        ALOGE("CUST_DATA(sensor=%d) failed: %d", sensor, ret);
        return ret;
    }

    *cust_cmd = pkt.cust_cmd;
    return 0;
}

HF_EXPORT int HfManagerRequestSelfTest(void *handle, int sensor, bool status) {
    return request_operation(handle, sensor, HF_MANAGER_REQUEST_TEST_DATA, status);
}

HF_EXPORT int HfManagerEnableSelfTest(void *handle, int sensor) {
    struct hf_manager_wrapper *mgr = handle;
    int err = validate_sensor(mgr, sensor);
    if (err < 0) {
        return err;
    }

    struct hf_manager_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.sensor_type = (uint8_t)sensor;
    cmd.action = HF_MANAGER_SENSOR_SELFTEST;
    return write_cmd(mgr->fd, &cmd);
}

HF_EXPORT void *HfLooperCreate(int fd, size_t size) {
    struct hf_looper_wrapper *looper = calloc(1, sizeof(*looper));
    if (!looper) {
        return NULL;
    }

    int requested = (int)size;
    size_t capacity = requested > HF_MIN_LOOPER_CAPACITY ? (size_t)requested
                                                         : (size_t)HF_MIN_LOOPER_CAPACITY;
    if (capacity > SIZE_MAX / sizeof(struct hf_manager_event)) {
        free(looper);
        return NULL;
    }

    looper->buffer = calloc(capacity, sizeof(struct hf_manager_event));
    if (!looper->buffer) {
        free(looper);
        return NULL;
    }

    looper->fd = fd;
    looper->capacity = capacity;

    for (int s = 0; s < HF_SENSOR_MAX; ++s) {
        looper->gain[s] = 1U;
    }

    if (fd >= 0) {
        for (int s = 1; s < HF_SENSOR_MAX; ++s) {
            struct info_packet pkt;
            memset(&pkt, 0, sizeof(pkt));
            pkt.sensor_type = (uint8_t)s;
            if (ioctl_retry(fd, HF_MANAGER_REQUEST_SENSOR_INFO, &pkt) == 0 &&
                pkt.info.gain > 0) {
                looper->gain[s] = pkt.info.gain;
            }
        }
    }

    return looper;
}

HF_EXPORT void HfLooperDestroy(void *handle) {
    struct hf_looper_wrapper *looper = handle;
    if (!looper) {
        return;
    }
    looper->fd = -1;
    free(looper->buffer);
    looper->buffer = NULL;
    free(looper);
}

static int convert_event(const struct hf_looper_wrapper *looper, sensors_event_t *dst,
                         const struct hf_manager_event *src) {
    uint8_t sensor_type = src->sensor_type;
    uint8_t action = src->action;

    if (sensor_type >= HF_SENSOR_MAX || action >= MAX_ACTION) {
        ALOGE("invalid sensor event: sensor_type=%u action=%u", sensor_type, action);
        return 0;
    }

    memset(dst, 0, sizeof(*dst));
    dst->reserved0 = action;

    if (action == FLUSH_ACTION) {
        dst->version = META_DATA_VERSION;
        dst->sensor = 0;
        dst->type = SENSOR_TYPE_META_DATA;
        dst->timestamp = src->timestamp;
        dst->meta_data.what = META_DATA_FLUSH_COMPLETE;
        dst->meta_data.sensor = sensor_type;
        return 1;
    }

    dst->version = sizeof(sensors_event_t);
    dst->sensor = sensor_type;
    dst->type = sensor_type;
    dst->timestamp = src->timestamp;

    uint32_t raw_gain = looper->gain[sensor_type];
    float gain = (float)(raw_gain > 0 ? raw_gain : 1U);

    switch (action) {
        case BIAS_ACTION:
        case TEMP_ACTION:
        case TEST_ACTION:
            for (int i = 0; i < 16; ++i) {
                dst->data[i] = (float)src->word[i];
            }
            return 1;

        case CALI_ACTION:
            if (sensor_type == HF_SENSOR_ACCELEROMETER || sensor_type == HF_SENSOR_GYROSCOPE) {
                dst->data[0] = (float)src->word[0];
                dst->data[1] = (float)src->word[1];
                dst->data[2] = (float)src->word[2];
                dst->acceleration.status = (int8_t)src->accurancy;
            } else {
                for (int i = 0; i < 16; ++i) {
                    dst->data[i] = (float)src->word[i];
                }
            }
            return 1;

        case RAW_ACTION:
            if (sensor_type == HF_SENSOR_ACCELEROMETER ||
                sensor_type == HF_SENSOR_MAGNETIC_FIELD ||
                sensor_type == HF_SENSOR_GYROSCOPE) {
                for (int i = 0; i < 3; ++i) {
                    dst->data[i] = (float)src->word[i] / gain;
                }
            } else if (sensor_type == HF_SENSOR_PRESSURE) {
                dst->data[0] = (float)src->word[0] / gain;
            } else {
                for (int i = 0; i < 16; ++i) {
                    dst->data[i] = (float)src->word[i] / gain;
                }
            }
            return 1;

        case DATA_ACTION:
            switch (sensor_type) {
                case HF_SENSOR_ACCELEROMETER:
                case HF_SENSOR_MAGNETIC_FIELD:
                case HF_SENSOR_GYROSCOPE:
                    for (int i = 0; i < 3; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                        dst->data[13 + i] = (float)src->word[3 + i] / gain;
                    }
                    dst->acceleration.status = (int8_t)src->accurancy;
                    break;

                case HF_SENSOR_ORIENTATION:
                case HF_SENSOR_GRAVITY:
                case HF_SENSOR_LINEAR_ACCELERATION:
                    for (int i = 0; i < 3; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    dst->acceleration.status = (int8_t)src->accurancy;
                    break;

                case HF_SENSOR_LIGHT:
                case HF_SENSOR_PRESSURE:
                case HF_SENSOR_PROXIMITY:
                    dst->data[0] = (float)src->word[0] / gain;
                    break;

                case HF_SENSOR_ROTATION_VECTOR:
                case HF_SENSOR_GAME_ROTATION_VECTOR:
                case HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR:
                    for (int i = 0; i < 4; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    break;

                case HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED:
                case HF_SENSOR_GYROSCOPE_UNCALIBRATED:
                case HF_SENSOR_ACCELEROMETER_UNCALIBRATED:
                    for (int i = 0; i < 6; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    break;

                case HF_SENSOR_STEP_COUNTER:
                    dst->u64.step_counter = (uint64_t)(uint32_t)src->word[0];
                    break;

                case HF_SENSOR_PICK_UP_GESTURE:
                    dst->type = 33171036;
                    dst->data[0] = (float)src->word[0] / gain;
                    break;

                case HF_SENSOR_SAR:
                    dst->type = 33171015;
                    for (int i = 0; i < 8; ++i) {
                        dst->data[i] = (float)src->word[i];
                    }
                    break;

                case 55:
                case 56:
                case 58:
                case 59:
                case 60:
                case 61:
                case 62:
                case 63:
                case 64:
                case 65:
                case 66:
                    dst->type = SENSOR_TYPE_DEVICE_PRIVATE_BASE | sensor_type;
                    for (int i = 0; i < 16; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    break;

                case HF_SENSOR_PS_FACTORY_STRM:
                    dst->type = 33171005;
                    dst->data[0] = (float)src->word[0] / gain;
                    break;

                case HF_SENSOR_ALS_FACTORY_STRM:
                    dst->type = 33171007;
                    for (int i = 0; i < 5; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    break;

                case HF_SENSOR_AOD:
                    dst->type = 33171029;
                    dst->data[0] = (float)src->word[0] / gain;
                    break;

                case HF_SENSOR_SAR_ALGO:
                    dst->type = 33171028;
                    for (int i = 0; i < 3; ++i) {
                        dst->data[i] = (float)src->word[i];
                    }
                    break;

                case HF_SENSOR_SAR_ALGO_1:
                    dst->type = 33171059;
                    for (int i = 0; i < 3; ++i) {
                        dst->data[i] = (float)src->word[i];
                    }
                    break;

                case HF_SENSOR_SAR_ALGO_2:
                    dst->type = 33171109;
                    for (int i = 0; i < 3; ++i) {
                        dst->data[i] = (float)src->word[i];
                    }
                    break;

                case HF_SENSOR_FRONT_CCT_FACTORY_STRM:
                    dst->type = 33171089;
                    for (int i = 0; i < 6; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    dst->data[6] = 1000.0f;
                    dst->data[7] = (float)src->word[6] / gain;
                    dst->data[8] = (float)src->word[7] / gain;
                    break;

                default:
                    for (int i = 0; i < 16; ++i) {
                        dst->data[i] = (float)src->word[i] / gain;
                    }
                    break;
            }
            return 1;

        default:
            return 0;
    }
}

static int looper_poll_and_read(struct hf_looper_wrapper *looper, sensors_event_t *data,
                                int max_count, int timeout_ms, bool retry_on_eintr) {
    if (!looper) {
        return -EINVAL;
    }
    if (looper->fd < 0) {
        return -ENODEV;
    }
    if (!data || max_count <= 0) {
        return 0;
    }

    struct pollfd pfd = {
        .fd = looper->fd,
        .events = POLLIN,
        .revents = 0,
    };

    int poll_ret;
    do {
        pfd.revents = 0;
        poll_ret = poll(&pfd, 1, timeout_ms);
    } while (retry_on_eintr && poll_ret < 0 && errno == EINTR);

    if (poll_ret < 0) {
        return retry_on_eintr ? 0 : poll_ret;
    }
    if (poll_ret == 0 || !(pfd.revents & POLLIN)) {
        return 0;
    }

    size_t max_events = looper->capacity < (size_t)max_count ? looper->capacity
                                                             : (size_t)max_count;
    size_t req_bytes = max_events * sizeof(struct hf_manager_event);

    ssize_t bytes_read;
    do {
        bytes_read = read(looper->fd, looper->buffer, req_bytes);
    } while (bytes_read < 0 && errno == EINTR);

    if (bytes_read < 0) {
        ALOGE("hf_manager read failed: %s (%d)", strerror(errno), errno);
        return 0;
    }
    if (bytes_read == 0) {
        return 0;
    }
    if ((size_t)bytes_read % sizeof(struct hf_manager_event) != 0) {
        ALOGE("hf_manager short/unaligned read: %zd bytes", bytes_read);
        return 0;
    }

    size_t raw_count = (size_t)bytes_read / sizeof(struct hf_manager_event);
    int out_count = 0;
    for (size_t i = 0; i < raw_count && out_count < max_count; ++i) {
        out_count += convert_event(looper, &data[out_count], &looper->buffer[i]);
    }
    return out_count;
}

HF_EXPORT int HfLooperEventLooperTimeout(void *handle, sensors_event_t *data, int max_count,
                                         int timeout_ms) {
    return looper_poll_and_read(handle, data, max_count, timeout_ms, true);
}

HF_EXPORT int HfLooperEventLooper(void *handle, sensors_event_t *data, int max_count) {
    return looper_poll_and_read(handle, data, max_count, -1, true);
}

HF_EXPORT int HfLooperEventLooperSignal(void *handle, sensors_event_t *data, int max_count) {
    return looper_poll_and_read(handle, data, max_count, -1, false);
}
