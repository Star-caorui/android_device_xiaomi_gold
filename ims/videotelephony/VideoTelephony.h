/*
 * Copyright (C) 2016 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <aidl/android/hardware/common/fmq/MQDescriptor.h>
#include <aidl/android/hardware/common/fmq/SynchronizedReadWrite.h>
#include <aidl/vendor/mediatek/hardware/videotelephony/BnVideoTelephony.h>
#include <android/log.h>
#include <fmq/AidlMessageQueue.h>
#include <fmq/EventFlag.h>

#include <cstdint>
#include <memory>

namespace aidl {
namespace vendor {
namespace mediatek {
namespace hardware {
namespace videotelephony {

using ::aidl::android::hardware::common::fmq::MQDescriptor;
using ::aidl::android::hardware::common::fmq::SynchronizedReadWrite;
using ::android::AidlMessageQueue;

#define VT_AIDL_LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, "VT AIDL", __VA_ARGS__)
#define VT_AIDL_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "VT AIDL", __VA_ARGS__)
#define VT_AIDL_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "VT AIDL", __VA_ARGS__)
#define VT_AIDL_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "VT AIDL", __VA_ARGS__)

#define VT_AIDL_IS_SET(s, f) ((s) & (f))
#define VT_AIDL_SET(s, f) ((s) |= (f))

#define VT_AIDL_MAX_DATA_SIZE (102400)

#define VT_AIDL_TRUE (1)
#define VT_AIDL_FALSE (0)

#define VT_AIDL_INIT_STATUS_SET_MODE_DONE (1U)
#define VT_AIDL_INIT_STATUS_SET_READQ_DONE (2U)
#define VT_AIDL_INIT_STATUS_SET_WRITEQ_DONE (4U)
#define VT_AIDL_INIT_STATUS_ALL_DONE (7U)

#define VT_AIDL_FMQ_NOT_EMPTY (1U)
#define VT_AIDL_FMQ_NOT_FULL (2U)
#define VT_AIDL_READ_WRITE_WAITING_TIME (0)

using vtAiDLFmq = AidlMessageQueue<int8_t, SynchronizedReadWrite>;

class VideoTelephony : public BnVideoTelephony {
  public:
    ndk::ScopedAStatus configureFmqMode(int32_t in_mode, int32_t* _aidl_return) override;
    ndk::ScopedAStatus configureFmqSyncRead(
            MQDescriptor<int8_t, SynchronizedReadWrite>* _aidl_return) override;
    ndk::ScopedAStatus configureFmqSyncWrite(
            MQDescriptor<int8_t, SynchronizedReadWrite>* _aidl_return) override;

    static void initAIDLInstance(VideoTelephony* instance);
    static VideoTelephony* getInstance();

    int getMode();

    static int isImsVideoCallon();
    static int isIMCBrun();

    std::unique_ptr<vtAiDLFmq> mWriteFmq;
    std::unique_ptr<vtAiDLFmq> mReadFmq;

    unsigned int mInitStatus = 0;

  private:
    int initialization();

    static VideoTelephony* sVideoTelephony;

    int mMode = 0;
};

}  // namespace videotelephony
}  // namespace hardware
}  // namespace mediatek
}  // namespace vendor
}  // namespace aidl
