/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "SensorsSubHal.h"

#include <android-base/file.h>
#include <log/log.h>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <sstream>

namespace android::hardware::sensors::V2_0::subhal::implementation {

namespace {

using ::android::hardware::Void;
using ::android::hardware::sensors::V1_0::MetaDataEventType;
using ::android::hardware::sensors::V1_0::SensorStatus;
using ::android::hardware::sensors::V2_0::implementation::ScopedWakelock;

constexpr const char* kHfManagerDevPath = "/dev/hf_manager";
constexpr int kOpenMaxRetries = 50;
constexpr int kOpenRetrySleepMs = 100;
constexpr int kReadyMaxRetries = 50;
constexpr int kReadyRetrySleepMs = 200;
constexpr int64_t kMaxKernelLatencyNs = 2000000000000LL;  // 2000 s (matches hf_manager.c)
constexpr size_t kPollReadBatchCount = 64;

SensorStatus clampSensorStatus(uint8_t accuracy) {
    if (accuracy > static_cast<uint8_t>(SensorStatus::ACCURACY_HIGH)) {
        return SensorStatus::ACCURACY_HIGH;
    }
    return static_cast<SensorStatus>(accuracy);
}

Event makeFlushCompleteEvent(int32_t sensorHandle, int64_t timestampNs) {
    Event ev{};
    std::memset(&ev.u, 0, sizeof(ev.u));
    ev.timestamp = timestampNs;
    ev.sensorHandle = sensorHandle;
    ev.sensorType = SensorType::META_DATA;
    ev.u.meta.what = MetaDataEventType::META_DATA_FLUSH_COMPLETE;
    return ev;
}

}  // namespace

int64_t SensorsSubHal::nowBoottimeNs() {
    struct timespec ts{};
    if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0) {
        return 0;
    }
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + static_cast<int64_t>(ts.tv_nsec);
}

SensorsSubHal::SensorsSubHal() {
    initHardwareOnce();
}

SensorsSubHal::~SensorsSubHal() {
    mRunning.store(false);
    wakePollThread();
    if (mPollThread.joinable()) {
        mPollThread.join();
    }
    mCalibration.flushAllDirty(nowBoottimeNs());
}

void SensorsSubHal::initHardwareOnce() {
    std::lock_guard<std::mutex> initLock(mInitMutex);
    if (mHwInitialized) {
        return;
    }

    int fd = -1;
    for (int attempt = 0; attempt < kOpenMaxRetries; ++attempt) {
        fd = TEMP_FAILURE_RETRY(open(kHfManagerDevPath, O_RDWR | O_CLOEXEC));
        if (fd >= 0) {
            break;
        }
        if (errno != ENOENT && errno != ENODEV && errno != EAGAIN) {
            ALOGE("Failed to open %s: %s", kHfManagerDevPath, strerror(errno));
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kOpenRetrySleepMs));
    }

    if (fd < 0) {
        ALOGE("Unable to open %s after retries; sensor list will be empty", kHfManagerDevPath);
        mHwInitialized = true;
        return;
    }
    mHfFd.reset(fd);

    // Wait for SCP nanohub device registration to settle.
    bool ready = false;
    for (int attempt = 0; attempt < kReadyMaxRetries; ++attempt) {
        hf_common_packet pkt{};
        if (TEMP_FAILURE_RETRY(ioctl(mHfFd.get(), HF_MANAGER_REQUEST_READY_STATUS, &pkt)) == 0 &&
            pkt.status) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kReadyRetrySleepMs));
    }
    if (!ready) {
        ALOGW("HF_MANAGER_REQUEST_READY_STATUS timed out; continuing with available sensors");
    }

    probeKernelSensors(mHfFd.get(), mProbedHw);

    bool registeredFlags[HF_SENSOR_MAX]{};
    for (size_t i = 0; i < HF_SENSOR_MAX; ++i) {
        registeredFlags[i] = mProbedHw[i].registered;
    }
    mCalibration.applyInitialCalibration(mHfFd.get(), registeredFlags);

    std::vector<LogicalSensor> catalog = buildSensorCatalog(mProbedHw);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        for (auto& entry : catalog) {
            const int32_t handle = entry.info.sensorHandle;
            const uint8_t hwType = entry.hwType;
            if (isWakeUpFlags(entry.info.flags)) {
                mWakeupHandles.insert(handle);
            }
            mSensorOrder.push_back(handle);
            if (hwType < HF_SENSOR_MAX) {
                mHwHandles[hwType].push_back(handle);
            }
            mSensors.emplace(handle, std::move(entry));
        }
    }

    int wakeFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeFd < 0) {
        ALOGE("Failed to create wake eventfd: %s", strerror(errno));
    } else {
        mWakeEventFd.reset(wakeFd);
        mRunning.store(true);
        mPollThread = std::thread(&SensorsSubHal::pollLoop, this);
    }

    ALOGI("Initialized gold SensorsSubHal with %zu logical sensors", mSensorOrder.size());
    mHwInitialized = true;
}

void SensorsSubHal::wakePollThread() const {
    if (mWakeEventFd.get() >= 0) {
        const uint64_t one = 1;
        TEMP_FAILURE_RETRY(write(mWakeEventFd.get(), &one, sizeof(one)));
    }
}

bool SensorsSubHal::sendHfEnableLocked(uint8_t hwType, int64_t delayNs, int64_t latencyNs,
                                       bool downSample) {
    if (mHfFd.get() < 0 || hwType == 0 || hwType >= HF_SENSOR_MAX) {
        return false;
    }

    hf_manager_cmd cmd{};
    cmd.sensor_type = hwType;
    cmd.action = HF_MANAGER_SENSOR_ENABLE;
    cmd.down_sample = downSample ? 1 : 0;
    cmd.length = sizeof(hf_manager_batch);

    hf_manager_batch batchParam{};
    batchParam.delay = std::max<int64_t>(0, delayNs);
    batchParam.latency = std::clamp<int64_t>(latencyNs, 0, kMaxKernelLatencyNs);
    std::memcpy(cmd.data, &batchParam, sizeof(batchParam));

    const ssize_t ret = TEMP_FAILURE_RETRY(write(mHfFd.get(), &cmd, sizeof(cmd)));
    if (!isHfWriteSuccess(ret)) {
        ALOGE("HF_MANAGER_SENSOR_ENABLE failed for hwType=%u (delay=%lld latency=%lld): ret=%zd "
              "errno=%d (%s)",
              hwType, static_cast<long long>(batchParam.delay),
              static_cast<long long>(batchParam.latency), ret, errno, strerror(errno));
        return false;
    }
    return true;
}

bool SensorsSubHal::sendHfDisableLocked(uint8_t hwType) {
    if (mHfFd.get() < 0 || hwType == 0 || hwType >= HF_SENSOR_MAX) {
        return false;
    }

    hf_manager_cmd cmd{};
    cmd.sensor_type = hwType;
    cmd.action = HF_MANAGER_SENSOR_DISABLE;
    cmd.down_sample = 0;
    cmd.length = 0;

    const ssize_t ret = TEMP_FAILURE_RETRY(write(mHfFd.get(), &cmd, sizeof(cmd)));
    if (!isHfWriteSuccess(ret)) {
        ALOGE("HF_MANAGER_SENSOR_DISABLE failed for hwType=%u: ret=%zd errno=%d (%s)", hwType, ret,
              errno, strerror(errno));
        return false;
    }
    return true;
}

bool SensorsSubHal::sendHfFlushLocked(uint8_t hwType) {
    if (mHfFd.get() < 0 || hwType == 0 || hwType >= HF_SENSOR_MAX) {
        return false;
    }

    hf_manager_cmd cmd{};
    cmd.sensor_type = hwType;
    cmd.action = HF_MANAGER_SENSOR_FLUSH;
    cmd.down_sample = 0;
    cmd.length = 0;

    const ssize_t ret = TEMP_FAILURE_RETRY(write(mHfFd.get(), &cmd, sizeof(cmd)));
    return isHfWriteSuccess(ret);
}

Result SensorsSubHal::syncHwChannelLocked(uint8_t hwType, bool* outTransitionedToDisabled) {
    if (outTransitionedToDisabled) {
        *outTransitionedToDisabled = false;
    }
    if (hwType == 0 || hwType >= HF_SENSOR_MAX) {
        return Result::BAD_VALUE;
    }

    HwChannelState& ch = mHwChannels[hwType];
    bool anyEnabled = false;
    bool allContinuous = true;
    int64_t bestDelayNs = LLONG_MAX;
    int64_t bestLatencyNs = LLONG_MAX;

    for (int32_t handle : mHwHandles[hwType]) {
        const auto it = mSensors.find(handle);
        if (it == mSensors.end() || !it->second.enabled) {
            continue;
        }
        anyEnabled = true;
        if (!isContinuousFlags(it->second.info.flags)) {
            allContinuous = false;
        }
        bestDelayNs = std::min(bestDelayNs, it->second.samplingPeriodNs);
        bestLatencyNs = std::min(bestLatencyNs, it->second.maxReportLatencyNs);
    }

    if (!anyEnabled) {
        if (ch.hwEnabled) {
            sendHfDisableLocked(hwType);
            ch.hwEnabled = false;
            ch.hwDelayNs = LLONG_MAX;
            ch.hwLatencyNs = LLONG_MAX;
            if (outTransitionedToDisabled) {
                *outTransitionedToDisabled = true;
            }
        }
        return Result::OK;
    }

    if (bestDelayNs == LLONG_MAX) bestDelayNs = 0;
    if (bestLatencyNs == LLONG_MAX) bestLatencyNs = 0;

    if (!ch.hwEnabled || ch.hwDelayNs != bestDelayNs || ch.hwLatencyNs != bestLatencyNs) {
        if (!sendHfEnableLocked(hwType, bestDelayNs, bestLatencyNs, allContinuous)) {
            return Result::INVALID_OPERATION;
        }
        ch.hwEnabled = true;
        ch.hwDelayNs = bestDelayNs;
        ch.hwLatencyNs = bestLatencyNs;
    }
    return Result::OK;
}

Return<void> SensorsSubHal::getSensorsList(ISensors::getSensorsList_cb _hidl_cb) {
    initHardwareOnce();

    std::vector<SensorInfo> out;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        out.reserve(mSensorOrder.size());
        for (int32_t handle : mSensorOrder) {
            const auto it = mSensors.find(handle);
            if (it != mSensors.end()) {
                out.push_back(it->second.info);
            }
        }
    }
    _hidl_cb(out);
    return Void();
}

Return<Result> SensorsSubHal::initialize(const sp<IHalProxyCallback>& halProxyCallback) {
    initHardwareOnce();
    if (mHfFd.get() < 0) {
        return Result::INVALID_OPERATION;
    }

    {
        std::lock_guard<std::mutex> cbLock(mCallbackMutex);
        mCallback = halProxyCallback;
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        mOperationMode = OperationMode::NORMAL;
        mSyntheticEvents.clear();

        for (auto& [handle, sensor] : mSensors) {
            sensor.enabled = false;
            sensor.samplingPeriodNs = sensor.defaultDelayNs;
            sensor.maxReportLatencyNs = 0;
            sensor.lastTimestampNs = INT64_MIN;
        }
        for (uint8_t hwType = 1; hwType < HF_SENSOR_MAX; ++hwType) {
            if (mHwChannels[hwType].hwEnabled) {
                sendHfDisableLocked(hwType);
            }
            mHwChannels[hwType] = HwChannelState{};
        }
    }

    mCalibration.flushAllDirty(nowBoottimeNs());
    return Result::OK;
}

Return<Result> SensorsSubHal::setOperationMode(OperationMode mode) {
    if (mode == OperationMode::NORMAL) {
        std::lock_guard<std::mutex> lock(mMutex);
        mOperationMode = OperationMode::NORMAL;
        return Result::OK;
    }
    // No sensor advertises SensorFlagBits::DATA_INJECTION; VTS requires BAD_VALUE.
    return Result::BAD_VALUE;
}

Return<Result> SensorsSubHal::activate(int32_t sensorHandle, bool enabled) {
    bool flushDirty = false;
    uint8_t hwType = 0;

    {
        std::lock_guard<std::mutex> lock(mMutex);
        auto it = mSensors.find(sensorHandle);
        if (it == mSensors.end()) {
            return Result::BAD_VALUE;
        }

        LogicalSensor& sensor = it->second;
        hwType = sensor.hwType;
        if (sensor.enabled == enabled) {
            return Result::OK;
        }

        const bool prevEnabled = sensor.enabled;
        sensor.enabled = enabled;
        if (enabled) {
            sensor.lastTimestampNs = INT64_MIN;
        }

        Result res = syncHwChannelLocked(hwType, &flushDirty);
        if (res != Result::OK) {
            sensor.enabled = prevEnabled;
            return res;
        }
    }

    if (flushDirty) {
        mCalibration.flushDirtyForHwSensor(hwType, nowBoottimeNs());
    }
    return Result::OK;
}

Return<Result> SensorsSubHal::batch(int32_t sensorHandle, int64_t samplingPeriodNs,
                                    int64_t maxReportLatencyNs) {
    if (maxReportLatencyNs < 0) {
        return Result::BAD_VALUE;
    }

    std::lock_guard<std::mutex> lock(mMutex);
    auto it = mSensors.find(sensorHandle);
    if (it == mSensors.end()) {
        return Result::BAD_VALUE;
    }

    LogicalSensor& sensor = it->second;
    const SensorFlagBits mode = extractReportingMode(sensor.info.flags);

    int64_t clampedPeriodNs = sensor.defaultDelayNs;
    if (mode == SensorFlagBits::CONTINUOUS_MODE || mode == SensorFlagBits::ON_CHANGE_MODE) {
        const int64_t minNs = std::max<int64_t>(0, static_cast<int64_t>(sensor.info.minDelay) * 1000LL);
        const int64_t maxNs = static_cast<int64_t>(sensor.info.maxDelay) * 1000LL;
        clampedPeriodNs = std::max(samplingPeriodNs, minNs);
        if (maxNs > 0 && clampedPeriodNs > maxNs) {
            clampedPeriodNs = maxNs;
        }
    }

    sensor.samplingPeriodNs = clampedPeriodNs;
    sensor.maxReportLatencyNs = std::min<int64_t>(maxReportLatencyNs, kMaxKernelLatencyNs);

    if (sensor.enabled) {
        return syncHwChannelLocked(sensor.hwType);
    }
    return Result::OK;
}

Return<Result> SensorsSubHal::flush(int32_t sensorHandle) {
    bool wakeSynthetic = false;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        auto it = mSensors.find(sensorHandle);
        if (it == mSensors.end()) {
            return Result::BAD_VALUE;
        }

        const LogicalSensor& sensor = it->second;
        if (!sensor.enabled || isOneShotFlags(sensor.info.flags)) {
            return Result::BAD_VALUE;
        }

        const uint8_t hwType = sensor.hwType;
        mHwChannels[hwType].pendingFlushHandles.push_back(sensorHandle);
        if (!sendHfFlushLocked(hwType)) {
            mHwChannels[hwType].pendingFlushHandles.pop_back();
            mSyntheticEvents.push_back(makeFlushCompleteEvent(sensorHandle, nowBoottimeNs()));
            wakeSynthetic = true;
        }
    }

    if (wakeSynthetic) {
        wakePollThread();
    }
    return Result::OK;
}

Return<Result> SensorsSubHal::injectSensorData(const Event& event) {
    if (event.sensorType == SensorType::ADDITIONAL_INFO) {
        return Result::INVALID_OPERATION;
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mSensors.find(event.sensorHandle) == mSensors.end()) {
            return Result::BAD_VALUE;
        }
        if (mOperationMode != OperationMode::DATA_INJECTION) {
            return Result::INVALID_OPERATION;
        }
    }

    postEvents({event});
    return Result::OK;
}

Return<void> SensorsSubHal::registerDirectChannel(const SharedMemInfo& /* mem */,
                                                  ISensors::registerDirectChannel_cb _hidl_cb) {
    _hidl_cb(Result::INVALID_OPERATION, -1);
    return Void();
}

Return<Result> SensorsSubHal::unregisterDirectChannel(int32_t /* channelHandle */) {
    return Result::INVALID_OPERATION;
}

Return<void> SensorsSubHal::configDirectReport(int32_t /* sensorHandle */,
                                               int32_t /* channelHandle */, RateLevel /* rate */,
                                               ISensors::configDirectReport_cb _hidl_cb) {
    _hidl_cb(Result::INVALID_OPERATION, 0);
    return Void();
}

void SensorsSubHal::postEvents(const std::vector<Event>& events) {
    if (events.empty()) {
        return;
    }

    sp<IHalProxyCallback> cb;
    {
        std::lock_guard<std::mutex> cbLock(mCallbackMutex);
        cb = mCallback;
    }
    if (cb == nullptr) {
        return;
    }

    bool hasWakeup = false;
    for (const Event& ev : events) {
        if (mWakeupHandles.count(ev.sensorHandle) > 0) {
            hasWakeup = true;
            break;
        }
    }

    ScopedWakelock wakelock = cb->createScopedWakelock(hasWakeup);
    cb->postEvents(events, std::move(wakelock));
}

void SensorsSubHal::processHfEvents(const hf_manager_event* rawEvents, size_t count,
                                    std::vector<Event>* outEvents,
                                    std::vector<uint8_t>* outDisabledHw) {
    const int64_t nowNs = nowBoottimeNs();

    for (size_t i = 0; i < count; ++i) {
        const hf_manager_event& ev = rawEvents[i];

        if (ev.action == BIAS_ACTION || ev.action == TEMP_ACTION || ev.action == CALI_ACTION) {
            mCalibration.handleCalibrationEvent(ev, nowNs);
            continue;
        }

        const uint8_t hwType = ev.sensor_type;
        if (hwType == 0 || hwType >= HF_SENSOR_MAX) {
            continue;
        }

        std::lock_guard<std::mutex> lock(mMutex);

        if (ev.action == FLUSH_ACTION) {
            auto& flushQueue = mHwChannels[hwType].pendingFlushHandles;
            if (!flushQueue.empty()) {
                const int32_t targetHandle = flushQueue.front();
                flushQueue.pop_front();
                if (mSensors.find(targetHandle) != mSensors.end()) {
                    const int64_t ts = (ev.timestamp > 0) ? ev.timestamp : nowNs;
                    outEvents->push_back(makeFlushCompleteEvent(targetHandle, ts));
                }
            }
            continue;
        }

        if (ev.action != DATA_ACTION || mOperationMode != OperationMode::NORMAL) {
            continue;
        }

        const uint32_t rawGain = mProbedHw[hwType].gain > 0 ? mProbedHw[hwType].gain : 1;
        const float gain = static_cast<float>(rawGain);
        const double dGain = static_cast<double>(rawGain);

        size_t activeSlots = 0;
        for (int32_t h : mHwHandles[hwType]) {
            auto it = mSensors.find(h);
            if (it != mSensors.end() && it->second.enabled) {
                ++activeSlots;
            }
        }
        if (activeSlots == 0) {
            continue;
        }

        const int64_t hwDelayNs = mHwChannels[hwType].hwDelayNs;
        bool needSyncHw = false;

        for (int32_t handle : mHwHandles[hwType]) {
            auto it = mSensors.find(handle);
            if (it == mSensors.end() || !it->second.enabled) {
                continue;
            }
            LogicalSensor& s = it->second;

            // One-shot sensors only trigger on non-zero state (ignore put-down 0 events).
            if ((hwType == HF_SENSOR_PICK_UP_GESTURE || hwType == HF_SENSOR_SIGNIFICANT_MOTION) &&
                ev.word[0] == 0) {
                continue;
            }

            // Per-slot decimation when calibrated and uncalibrated handles share one physical
            // channel at different requested periods.
            if (activeSlots > 1 && isContinuousFlags(s.info.flags) && hwDelayNs > 0 &&
                hwDelayNs < LLONG_MAX && s.samplingPeriodNs > hwDelayNs &&
                s.lastTimestampNs != INT64_MIN) {
                const int64_t minInterval = s.samplingPeriodNs - (hwDelayNs / 2);
                if ((ev.timestamp - s.lastTimestampNs) < minInterval) {
                    continue;
                }
            }

            int64_t ts = (ev.timestamp > 0) ? ev.timestamp : nowNs;
            if (isContinuousFlags(s.info.flags) && s.lastTimestampNs != INT64_MIN &&
                ts <= s.lastTimestampNs) {
                ts = s.lastTimestampNs + 1;
            }
            s.lastTimestampNs = ts;

            Event out{};
            std::memset(&out.u, 0, sizeof(out.u));
            out.timestamp = ts;
            out.sensorHandle = handle;
            out.sensorType = s.info.type;

            if (s.derived == DerivedKind::UNCALIBRATED_FROM_BASE) {
                out.u.uncal.x = static_cast<float>(
                        (static_cast<int64_t>(ev.word[0]) + static_cast<int64_t>(ev.word[3])) /
                        dGain);
                out.u.uncal.y = static_cast<float>(
                        (static_cast<int64_t>(ev.word[1]) + static_cast<int64_t>(ev.word[4])) /
                        dGain);
                out.u.uncal.z = static_cast<float>(
                        (static_cast<int64_t>(ev.word[2]) + static_cast<int64_t>(ev.word[5])) /
                        dGain);
                out.u.uncal.x_bias = static_cast<float>(ev.word[3]) / gain;
                out.u.uncal.y_bias = static_cast<float>(ev.word[4]) / gain;
                out.u.uncal.z_bias = static_cast<float>(ev.word[5]) / gain;
            } else if (s.derived == DerivedKind::WAKE_STEP_DETECTOR) {
                out.u.scalar = 1.0f;
            } else {
                switch (hwType) {
                    case HF_SENSOR_ACCELEROMETER:
                    case HF_SENSOR_MAGNETIC_FIELD:
                    case HF_SENSOR_ORIENTATION:
                    case HF_SENSOR_GYROSCOPE:
                    case HF_SENSOR_GRAVITY:
                    case HF_SENSOR_LINEAR_ACCELERATION:
                        out.u.vec3.x = static_cast<float>(ev.word[0]) / gain;
                        out.u.vec3.y = static_cast<float>(ev.word[1]) / gain;
                        out.u.vec3.z = static_cast<float>(ev.word[2]) / gain;
                        out.u.vec3.status = clampSensorStatus(ev.accurancy);
                        break;

                    case HF_SENSOR_MAGNETIC_FIELD_UNCALIBRATED:
                    case HF_SENSOR_GYROSCOPE_UNCALIBRATED:
                    case HF_SENSOR_ACCELEROMETER_UNCALIBRATED:
                        out.u.uncal.x = static_cast<float>(ev.word[0]) / gain;
                        out.u.uncal.y = static_cast<float>(ev.word[1]) / gain;
                        out.u.uncal.z = static_cast<float>(ev.word[2]) / gain;
                        out.u.uncal.x_bias = static_cast<float>(ev.word[3]) / gain;
                        out.u.uncal.y_bias = static_cast<float>(ev.word[4]) / gain;
                        out.u.uncal.z_bias = static_cast<float>(ev.word[5]) / gain;
                        break;

                    case HF_SENSOR_GAME_ROTATION_VECTOR:
                        out.u.vec4.x = static_cast<float>(ev.word[0]) / gain;
                        out.u.vec4.y = static_cast<float>(ev.word[1]) / gain;
                        out.u.vec4.z = static_cast<float>(ev.word[2]) / gain;
                        out.u.vec4.w = static_cast<float>(ev.word[3]) / gain;
                        break;

                    case HF_SENSOR_ROTATION_VECTOR:
                    case HF_SENSOR_GEOMAGNETIC_ROTATION_VECTOR:
                        out.u.data[0] = static_cast<float>(ev.word[0]) / gain;
                        out.u.data[1] = static_cast<float>(ev.word[1]) / gain;
                        out.u.data[2] = static_cast<float>(ev.word[2]) / gain;
                        out.u.data[3] = static_cast<float>(ev.word[3]) / gain;
                        out.u.data[4] = 0.0f;
                        break;

                    case HF_SENSOR_LIGHT:
                    case HF_SENSOR_PRESSURE:
                    case HF_SENSOR_PROXIMITY:
                    case HF_SENSOR_DEVICE_ORIENTATION:
                        out.u.scalar = static_cast<float>(ev.word[0]) / gain;
                        break;

                    case HF_SENSOR_STEP_DETECTOR:
                    case HF_SENSOR_TILT_DETECTOR:
                        out.u.scalar = 1.0f;
                        break;

                    case HF_SENSOR_SIGNIFICANT_MOTION:
                    case HF_SENSOR_PICK_UP_GESTURE:
                        out.u.scalar = 1.0f;
                        s.enabled = false;
                        needSyncHw = true;
                        break;

                    case HF_SENSOR_STEP_COUNTER: {
                        const uint32_t rawSteps = static_cast<uint32_t>(ev.word[0]);
                        if (mStepCounterInit && rawSteps < mLastRawSteps &&
                            (mLastRawSteps - rawSteps) > 0x80000000U) {
                            mStepWrapOffset += (1ULL << 32);
                        }
                        mLastRawSteps = rawSteps;
                        mStepCounterInit = true;
                        out.u.stepCount = mStepWrapOffset + static_cast<uint64_t>(rawSteps);
                        break;
                    }

                    case HF_SENSOR_SAR:
                        for (size_t k = 0; k < 8; ++k) {
                            out.u.data[k] = static_cast<float>(ev.word[k]);
                        }
                        break;

                    case HF_SENSOR_PS_FACTORY_STRM:
                        out.u.data[0] = static_cast<float>(ev.word[0]) / gain;
                        break;

                    case HF_SENSOR_ALS_FACTORY_STRM:
                        for (size_t k = 0; k < 5; ++k) {
                            out.u.data[k] = static_cast<float>(ev.word[k]) / gain;
                        }
                        break;

                    case HF_SENSOR_AOD:
                        out.u.data[0] = static_cast<float>(ev.word[0]) / gain;
                        break;

                    case HF_SENSOR_SAR_ALGO:
                    case HF_SENSOR_SAR_ALGO_1:
                    case HF_SENSOR_SAR_ALGO_2:
                        for (size_t k = 0; k < 3; ++k) {
                            out.u.data[k] = static_cast<float>(ev.word[k]);
                        }
                        break;

                    case HF_SENSOR_FRONT_CCT_FACTORY_STRM:
                        for (size_t k = 0; k < 6; ++k) {
                            out.u.data[k] = static_cast<float>(ev.word[k]) / gain;
                        }
                        out.u.data[6] = 1000.0f;
                        out.u.data[7] = static_cast<float>(ev.word[6]) / gain;
                        out.u.data[8] = static_cast<float>(ev.word[7]) / gain;
                        break;

                    default:
                        for (size_t k = 0; k < 16; ++k) {
                            out.u.data[k] = static_cast<float>(ev.word[k]) / gain;
                        }
                        break;
                }
            }

            outEvents->push_back(out);
        }

        if (needSyncHw) {
            bool disabled = false;
            syncHwChannelLocked(hwType, &disabled);
            if (disabled) {
                outDisabledHw->push_back(hwType);
            }
        }
    }
}

void SensorsSubHal::pollLoop() {
    hf_manager_event rawBuf[kPollReadBatchCount];
    std::vector<Event> batchEvents;
    std::vector<uint8_t> disabledHw;
    batchEvents.reserve(kPollReadBatchCount * 2);

    while (mRunning.load()) {
        struct pollfd pfds[2]{};
        pfds[0].fd = mHfFd.get();
        pfds[0].events = POLLIN;
        pfds[1].fd = mWakeEventFd.get();
        pfds[1].events = POLLIN;

        const int pollRet = TEMP_FAILURE_RETRY(poll(pfds, 2, -1));
        if (pollRet < 0) {
            ALOGE("poll(/dev/hf_manager) failed: %s", strerror(errno));
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        batchEvents.clear();
        disabledHw.clear();

        if (pfds[1].revents & POLLIN) {
            uint64_t val = 0;
            TEMP_FAILURE_RETRY(read(mWakeEventFd.get(), &val, sizeof(val)));
            if (!mRunning.load()) {
                break;
            }
            std::lock_guard<std::mutex> lock(mMutex);
            while (!mSyntheticEvents.empty()) {
                batchEvents.push_back(mSyntheticEvents.front());
                mSyntheticEvents.pop_front();
            }
        }

        if (pfds[0].revents & (POLLIN | POLLRDNORM)) {
            for (;;) {
                // Kernel hf_manager_read returns 0 immediately (non-blocking) when FIFO is empty.
                const ssize_t bytesRead =
                        TEMP_FAILURE_RETRY(read(mHfFd.get(), rawBuf, sizeof(rawBuf)));
                if (bytesRead <= 0) {
                    if (bytesRead < 0 && errno != EAGAIN) {
                        ALOGE("read(/dev/hf_manager) failed: %s", strerror(errno));
                    }
                    break;
                }

                const size_t evCount =
                        static_cast<size_t>(bytesRead) / sizeof(hf_manager_event);
                if (evCount == 0) {
                    break;
                }

                processHfEvents(rawBuf, evCount, &batchEvents, &disabledHw);
                if (evCount < kPollReadBatchCount) {
                    break;
                }
            }
        }

        if (!batchEvents.empty()) {
            postEvents(batchEvents);
        }
        if (!disabledHw.empty()) {
            const int64_t nowNs = nowBoottimeNs();
            for (uint8_t hwType : disabledHw) {
                mCalibration.flushDirtyForHwSensor(hwType, nowNs);
            }
        }
    }
}

Return<void> SensorsSubHal::debug(const hidl_handle& fd, const hidl_vec<hidl_string>& /* args */) {
    if (fd.getNativeHandle() == nullptr || fd->numFds < 1) {
        return Void();
    }

    std::ostringstream os;
    os << "=== " << getName() << " ===\n";
    os << "  hf_manager fd: " << mHfFd.get()
       << ", poll thread running: " << (mRunning.load() ? "yes" : "no") << "\n";

    {
        std::lock_guard<std::mutex> lock(mMutex);
        os << "  operation mode: "
           << (mOperationMode == OperationMode::NORMAL ? "NORMAL" : "DATA_INJECTION") << "\n";
        os << "  Logical sensors (" << mSensorOrder.size() << "):\n";
        for (int32_t handle : mSensorOrder) {
            const auto it = mSensors.find(handle);
            if (it == mSensors.end()) continue;
            const LogicalSensor& s = it->second;
            const uint8_t hw = s.hwType;
            os << "    handle=" << handle << " (hw=" << static_cast<unsigned>(hw)
               << ", gain=" << mProbedHw[hw].gain << ") name='" << s.info.name << "' vendor='"
               << s.info.vendor << "' type=" << static_cast<int32_t>(s.info.type) << " ("
               << s.info.typeAsString << ") flags=0x" << std::hex << s.info.flags << std::dec
               << " enabled=" << (s.enabled ? "1" : "0") << " periodNs=" << s.samplingPeriodNs
               << " latencyNs=" << s.maxReportLatencyNs
               << " pendingFlushes=" << mHwChannels[hw].pendingFlushHandles.size() << "\n";
        }
    }

    mCalibration.dump(os);
    android::base::WriteStringToFd(os.str(), fd->data[0]);
    return Void();
}

}  // namespace android::hardware::sensors::V2_0::subhal::implementation

extern "C" __attribute__((visibility("default")))
::android::hardware::sensors::V2_0::implementation::ISensorsSubHal* sensorsHalGetSubHal(
        uint32_t* version) {
    static ::android::hardware::sensors::V2_0::subhal::implementation::SensorsSubHal subHal;
    *version = SUB_HAL_2_0_VERSION;
    return &subHal;
}
