/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "vendor.mediatek.hardware.mms-service"

#include "Mms.h"

#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

#include <cstdlib>
#include <memory>
#include <string>

int main() {
    using ::aidl::vendor::mediatek::hardware::mms::IMms;
    using ::aidl::vendor::mediatek::hardware::mms::Mms;

    ABinderProcess_setThreadPoolMaxThreadCount(4);

    std::shared_ptr<Mms> service = ::ndk::SharedRefBase::make<Mms>();
    if (IMms::descriptor == nullptr) {
        ALOGE("[MMService] add MMS service(AIDL) fail, MMService::descriptor is null");
        return EXIT_FAILURE;
    }

    const std::string instance = std::string(IMms::descriptor) + "/default";
    const binder_status_t status =
            AServiceManager_registerLazyService(service->asBinder().get(), instance.c_str());
    if (status != STATUS_OK) {
        ALOGE("[MMService] add MMS service(AIDL) fail[%d]", status);
    }
    ALOGD("[MMService] add MMS service(AIDL) success[%d]", status);

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
