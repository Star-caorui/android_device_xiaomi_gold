/*
 * Copyright 2018, The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

#include <string>

#include "VideoTelephony.h"

using ::aidl::vendor::mediatek::hardware::videotelephony::VideoTelephony;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);

    ALOGI("[VT][SRV]before VTService_AiDL_instantiate");

    std::shared_ptr<VideoTelephony> vt = ndk::SharedRefBase::make<VideoTelephony>();
    const std::string instance = std::string() + VideoTelephony::descriptor + "/default";
    binder_status_t status = AServiceManager_addService(vt->asBinder().get(), instance.c_str());
    if (status != STATUS_OK) {
        ALOGE("[VT][SRV] VideoTelephony AIDL add service failed!!");
    } else {
        ALOGI("[VT][SRV]after VTService_AiDL_instantiate");
        VideoTelephony::initAIDLInstance(vt.get());
        ABinderProcess_joinThreadPool();
    }

    ALOGI("[VT][SRV] VideoTelephony : aidl service is terminating...");
    return 0;
}
