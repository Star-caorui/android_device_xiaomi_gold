/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "CalibrationManager.h"
#include "SensorCatalog.h"
#include "hf_manager_io.h"

#include <V2_0/SubHal.h>
#include <android-base/unique_fd.h>

#include <array>
#include <atomic>
#include <climits>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace android::hardware::sensors::V2_0::subhal::implementation {

using ::android::sp;
using ::android::hardware::hidl_handle;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::sensors::V1_0::Event;
using ::android::hardware::sensors::V1_0::OperationMode;
using ::android::hardware::sensors::V1_0::RateLevel;
using ::android::hardware::sensors::V1_0::Result;
using ::android::hardware::sensors::V1_0::SensorInfo;
using ::android::hardware::sensors::V1_0::SharedMemInfo;
using ::android::hardware::sensors::V2_0::implementation::IHalProxyCallback;
using ::android::hardware::sensors::V2_0::implementation::ISensorsSubHal;

class SensorsSubHal : public ISensorsSubHal {
  public:
    SensorsSubHal();
    ~SensorsSubHal() override;

    // ISensors / ISensorsSubHal V2.0 interface
    Return<void> getSensorsList(ISensors::getSensorsList_cb _hidl_cb) override;
    Return<Result> setOperationMode(OperationMode mode) override;
    Return<Result> activate(int32_t sensorHandle, bool enabled) override;
    Return<Result> initialize(const sp<IHalProxyCallback>& halProxyCallback) override;
    Return<Result> batch(int32_t sensorHandle, int64_t samplingPeriodNs,
                         int64_t maxReportLatencyNs) override;
    Return<Result> flush(int32_t sensorHandle) override;
    Return<Result> injectSensorData(const Event& event) override;
    Return<void> registerDirectChannel(const SharedMemInfo& mem,
                                       ISensors::registerDirectChannel_cb _hidl_cb) override;
    Return<Result> unregisterDirectChannel(int32_t channelHandle) override;
    Return<void> configDirectReport(int32_t sensorHandle, int32_t channelHandle, RateLevel rate,
                                    ISensors::configDirectReport_cb _hidl_cb) override;
    Return<void> debug(const hidl_handle& fd, const hidl_vec<hidl_string>& args) override;
    const std::string getName() override { return "gold-scp-subhal"; }

  private:
    struct HwChannelState {
        bool hwEnabled = false;
        int64_t hwDelayNs = LLONG_MAX;
        int64_t hwLatencyNs = LLONG_MAX;
        std::deque<int32_t> pendingFlushHandles;
    };

    static int64_t nowBoottimeNs();

    void initHardwareOnce();
    Result syncHwChannelLocked(uint8_t hwType, bool* outTransitionedToDisabled = nullptr);
    bool sendHfEnableLocked(uint8_t hwType, int64_t delayNs, int64_t latencyNs, bool downSample);
    bool sendHfDisableLocked(uint8_t hwType);
    bool sendHfFlushLocked(uint8_t hwType);
    void wakePollThread() const;
    void pollLoop();
    void processHfEvents(const hf_manager_event* rawEvents, size_t count,
                         std::vector<Event>* outEvents, std::vector<uint8_t>* outDisabledHw);
    void postEvents(const std::vector<Event>& events);

    mutable std::mutex mInitMutex;
    bool mHwInitialized = false;

    android::base::unique_fd mHfFd;
    android::base::unique_fd mWakeEventFd;
    ProbedHwSensor mProbedHw[HF_SENSOR_MAX]{};
    std::unordered_set<int32_t> mWakeupHandles;

    mutable std::mutex mMutex;
    std::vector<int32_t> mSensorOrder;
    std::unordered_map<int32_t, LogicalSensor> mSensors;
    std::array<std::vector<int32_t>, HF_SENSOR_MAX> mHwHandles{};
    std::array<HwChannelState, HF_SENSOR_MAX> mHwChannels{};
    std::deque<Event> mSyntheticEvents;
    OperationMode mOperationMode = OperationMode::NORMAL;

    bool mStepCounterInit = false;
    uint32_t mLastRawSteps = 0;
    uint64_t mStepWrapOffset = 0;

    mutable std::mutex mCallbackMutex;
    sp<IHalProxyCallback> mCallback;

    CalibrationManager mCalibration;

    std::atomic<bool> mRunning{false};
    std::thread mPollThread;
};

}  // namespace android::hardware::sensors::V2_0::subhal::implementation
