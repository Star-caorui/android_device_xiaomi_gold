/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// MediaTek's Codec2 service: serves the component store of libcodec2_mtk_c2store.so
// through the platform's Codec2 HAL libraries. Follows the example service in
// frameworks/av/media/codec2/hal/services.

#define LOG_TAG "android.hardware.media.c2-mediatek"

#include <csignal>
#include <memory>
#include <string>

#include <android-base/logging.h>
#include <android-base/properties.h>
#include <minijail.h>

#include <C2Component.h>

// HIDL
#include <binder/ProcessState.h>
#include <codec2/hidl/1.2/ComponentStore.h>
#include <hidl/HidlTransportSupport.h>

// AIDL
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <codec2/aidl/ComponentStore.h>

namespace android {
// Defined in libcodec2_mtk_c2store.so.
std::shared_ptr<C2ComponentStore> GetCodec2MtkComponentStore();
}  // namespace android

namespace {

constexpr char kBaseSeccompPolicyPath[] =
        "/vendor/etc/seccomp_policy/android.hardware.media.c2@1.2-mediatek-seccomp-policy";
constexpr char kExtSeccompPolicyPath[] =
        "/vendor/etc/seccomp_policy/android.hardware.media.c2@1.2-extended-seccomp-policy";

// Several threads, so that a blocking call on one codec does not hold up the others.
constexpr int kThreadCount = 8;

constexpr char kInstance[] = "default";

int runAidlService() {
    using namespace ::aidl::android::hardware::media::c2;

    ABinderProcess_setThreadPoolMaxThreadCount(kThreadCount);
    ABinderProcess_startThreadPool();

    std::shared_ptr<C2ComponentStore> c2Store = ::android::GetCodec2MtkComponentStore();
    if (c2Store == nullptr) {
        LOG(ERROR) << "Cannot create MediaTek's component store.";
        return 1;
    }

    LOG(DEBUG) << "Instantiating Codec2's IComponentStore AIDL service...";
    std::shared_ptr<IComponentStore> store =
            ::ndk::SharedRefBase::make<utils::ComponentStore>(c2Store);

    const std::string serviceName = std::string(IComponentStore::descriptor) + "/" + kInstance;
    binder_exception_t ex = AServiceManager_addService(store->asBinder().get(),
                                                       serviceName.c_str());
    if (ex != EX_NONE) {
        LOG(ERROR) << "Cannot register Codec2's IComponentStore AIDL service with instance name \""
                   << serviceName << "\".";
        return 1;
    }
    LOG(DEBUG) << "Codec2's IComponentStore AIDL service registered. Instance name: \""
               << serviceName << "\".";

    ABinderProcess_joinThreadPool();
    return 1;
}

int runHidlService() {
    using namespace ::android;
    using namespace ::android::hardware::media::c2::V1_2;

    // vndbinder carries vendor-to-vendor binder calls.
    ProcessState::initWithDriver("/dev/vndbinder");
    ProcessState::self()->startThreadPool();
    hardware::configureRpcThreadpool(kThreadCount, true /* callerWillJoin */);

    std::shared_ptr<C2ComponentStore> c2Store = GetCodec2MtkComponentStore();
    if (c2Store == nullptr) {
        LOG(ERROR) << "Cannot create MediaTek's component store.";
        return 1;
    }

    LOG(DEBUG) << "Instantiating Codec2's IComponentStore HIDL service...";
    sp<IComponentStore> store = new utils::ComponentStore(c2Store);
    if (store->registerAsService(kInstance) != OK) {
        LOG(ERROR) << "Cannot register Codec2's IComponentStore HIDL service with instance name \""
                   << kInstance << "\".";
        return 1;
    }
    LOG(DEBUG) << "Codec2's IComponentStore HIDL service registered. Instance name: \""
               << kInstance << "\".";

    hardware::joinRpcThreadpool();
    return 1;
}

}  // namespace

int main(int /* argc */, char** /* argv */) {
    const bool aidl = ::android::base::GetProperty("media.c2.hal.selection", "hidl") == "aidl";
    LOG(DEBUG) << "android.hardware.media.c2" << (aidl ? "-V1" : "@1.2")
               << "-mediatek starting...";

    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        PLOG(ERROR) << "couldn't catch sig_ign";
    }

    // As in stock's service, MediaTek's decoder and encoder libraries are linked to
    // this binary, so they are loaded before the filter is in place. The store opens
    // them by name later.
    ::android::SetUpMinijail(kBaseSeccompPolicyPath, kExtSeccompPolicyPath);

    return aidl ? runAidlService() : runHidlService();
}
