/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

// Dolby's Codec2 service: serves the component store of libcodec2_store_dolby.so
// through the platform's Codec2 HAL libraries. Follows the example service in
// frameworks/av/media/codec2/hal/services; like stock's, it sets up no seccomp filter.

#define LOG_TAG "vendor.dolby.media.c2-default-service-dax"

#include <csignal>
#include <memory>
#include <string>

#include <android-base/logging.h>

#include <C2Component.h>

// HIDL
#include <binder/ProcessState.h>
#include <codec2/hidl/1.0/ComponentStore.h>
#include <hidl/HidlTransportSupport.h>

// AIDL
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <codec2/aidl/ComponentStore.h>
#include <codec2/aidl/ParamTypes.h>

namespace android {
// Defined in libcodec2_store_dolby.so.
std::shared_ptr<C2ComponentStore> GetCodec2DolbyComponentStore();
}  // namespace android

namespace {

constexpr int kThreadCount = 8;

// Dolby's store is registered next to MediaTek's "default".
constexpr char kInstance[] = "default9";

int runAidlService() {
    using namespace ::aidl::android::hardware::media::c2;

    ABinderProcess_setThreadPoolMaxThreadCount(kThreadCount);
    ABinderProcess_startThreadPool();

    std::shared_ptr<C2ComponentStore> c2Store = ::android::GetCodec2DolbyComponentStore();
    if (c2Store == nullptr) {
        LOG(ERROR) << "Cannot create Dolby's component store.";
        return 1;
    }

    LOG(DEBUG) << "Instantiating Dolby Codec2's IComponentStore AIDL service...";
    std::shared_ptr<IComponentStore> store =
            ::ndk::SharedRefBase::make<utils::ComponentStore>(c2Store);

    const std::string serviceName = std::string(IComponentStore::descriptor) + "/" + kInstance;
    binder_exception_t ex = AServiceManager_addService(store->asBinder().get(),
                                                       serviceName.c_str());
    if (ex != EX_NONE) {
        LOG(ERROR) << "Cannot register Dolby Codec2's IComponentStore service with instance "
                      "name \"" << serviceName << "\".";
        return 1;
    }
    LOG(DEBUG) << "Dolby Codec2's IComponentStore service registered. Instance name: \""
               << serviceName << "\".";

    ABinderProcess_joinThreadPool();
    return 1;
}

int runHidlService() {
    using namespace ::android;
    using namespace ::android::hardware::media::c2::V1_0;

    ProcessState::initWithDriver("/dev/vndbinder");
    ProcessState::self()->startThreadPool();
    hardware::configureRpcThreadpool(kThreadCount, true /* callerWillJoin */);

    std::shared_ptr<C2ComponentStore> c2Store = GetCodec2DolbyComponentStore();
    if (c2Store == nullptr) {
        LOG(ERROR) << "Cannot create Dolby's component store.";
        return 1;
    }

    LOG(DEBUG) << "Instantiating Dolby Codec2's IComponentStore HIDL service...";
    sp<IComponentStore> store = new utils::ComponentStore(c2Store);
    if (store->registerAsService(kInstance) != OK) {
        LOG(ERROR) << "Cannot register Dolby Codec2's IComponentStore service with instance "
                      "name \"" << kInstance << "\".";
        return 1;
    }
    LOG(DEBUG) << "Dolby Codec2's IComponentStore service registered. Instance name: \""
               << kInstance << "\".";

    hardware::joinRpcThreadpool();
    return 1;
}

}  // namespace

int main(int /* argc */, char** /* argv */) {
    const bool aidl = ::aidl::android::hardware::media::c2::utils::IsSelected();
    LOG(DEBUG) << "vendor.dolby.media.c2" << (aidl ? "-V1" : "@1.0") << "-service-dax starting...";

    signal(SIGPIPE, SIG_IGN);

    return aidl ? runAidlService() : runHidlService();
}
