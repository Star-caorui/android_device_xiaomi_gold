/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "MTKPrimaryDevicesHalClient"

#include "MTKPrimaryDevicesHalClient.h"

#include <cstring>
#include <vector>

#include <aidl/android/hardware/audio/core/VendorParameter.h>
#include <android/binder_manager.h>
#include <log/log.h>
#include <media/AudioParameter.h>

namespace android {

using ::aidl::android::hardware::audio::core::IModule;
using ::aidl::android::hardware::audio::core::VendorParameter;

static_assert(sizeof(MTKDeviceHalAidl) == 0x50, "MTKDeviceHalAidl size must match stock ABI");
static_assert(sizeof(MTKPrimaryDevicesHalClientImpl) == 0x40,
              "MTKPrimaryDevicesHalClientImpl size must match stock ABI");

namespace {

pthread_mutex_t gInstanceLock = PTHREAD_MUTEX_INITIALIZER;
MTKPrimaryDevicesHalClient* gInstance = nullptr;

}  // namespace

MTKPrimaryDevicesHalClient* MTKPrimaryDevicesHalClient::getInstance() {
    pthread_mutex_lock(&gInstanceLock);
    if (gInstance == nullptr) {
        ALOGD("CreateMTKPrimaryDevicesHalClient +Begin");
        gInstance = new MTKPrimaryDevicesHalClientImpl();
        ALOGD("CreateMTKPrimaryDevicesHalClient -End");
    }
    MTKPrimaryDevicesHalClient* instance = gInstance;
    pthread_mutex_unlock(&gInstanceLock);
    return instance;
}

status_t MTKPrimaryDevicesHalClient::destroyInstance() {
    pthread_mutex_lock(&gInstanceLock);
    status_t status = NO_INIT;
    if (gInstance != nullptr) {
        ALOGD("DestroyMTKPrimaryDevicesHalClient +Begin");
        delete gInstance;
        gInstance = nullptr;
        ALOGD("DestroyMTKPrimaryDevicesHalClient -End");
        status = OK;
    } else {
        ALOGD("DestroyMTKPrimaryDevicesHalClient NO_INIT");
    }
    pthread_mutex_unlock(&gInstanceLock);
    return status;
}

MTKPrimaryDevicesHalClientImpl::MTKPrimaryDevicesHalClientImpl() {
    pthread_mutex_init(&mLock, nullptr);
    mDevicesFactory = MTKDevicesFactoryHalInterface::create_aidl();
    if (mDevicesFactory != nullptr) {
        sp<MTKDeviceHalInterface> dev;
        status_t rc = mDevicesFactory->openDevice("primary", &dev);
        if (rc == OK) {
            ALOGD("mPrimaryDev is created first");
            mPrimaryDev = dev;
        } else {
            ALOGE("MTKPrimaryDevicesHalClientImpl() error %d loading module primary", rc);
            mPrimaryDev.clear();
        }
    }
}

MTKPrimaryDevicesHalClientImpl::~MTKPrimaryDevicesHalClientImpl() {
    ALOGD("~MTKPrimaryDevicesHalClientImpl");
    mDevicesFactory.clear();
    mPrimaryDev.clear();
    pthread_mutex_destroy(&mLock);
}

status_t MTKPrimaryDevicesHalClientImpl::setParameters(const String8& kvPairs) {
    if (mPrimaryDev == nullptr) {
        ALOGE("%s NO_INIT", __func__);
        return NO_INIT;
    }
    ALOGD("setParameters() %s", kvPairs.c_str());
    pthread_mutex_lock(&mLock);
    status_t rc = mPrimaryDev->setParameters(kvPairs);
    pthread_mutex_unlock(&mLock);
    return rc;
}

String8 MTKPrimaryDevicesHalClientImpl::getParameters(const String8& keys) {
    if (mPrimaryDev == nullptr) {
        ALOGE("%s NO_INIT", __func__);
        return String8();
    }
    ALOGD("getParameters() Send %s", keys.c_str());
    String8 values;
    pthread_mutex_lock(&mLock);
    status_t rc = mPrimaryDev->getParameters(keys, &values);
    if (rc != OK) {
        ALOGE("%s Error result %d", __func__, rc);
        pthread_mutex_unlock(&mLock);
        return String8();
    }
    ALOGD("getParameters() Receive %s", values.c_str());
    pthread_mutex_unlock(&mLock);
    return values;
}

sp<MTKDevicesFactoryHalInterface> MTKDevicesFactoryHalInterface::create_aidl() {
    ALOGD("%s()", __func__);
    return sp<MTKDevicesFactoryHalAidl>::make();
}

status_t MTKDevicesFactoryHalAidl::openDevice(const char* name,
                                              sp<MTKDeviceHalInterface>* device) {
    if (name == nullptr || device == nullptr) {
        return BAD_VALUE;
    }
    ALOGD("%s() name: %s, device: %p", __func__, name, static_cast<void*>(device));
    const char* serviceInstance = (strcmp(name, "primary") == 0) ? "default" : name;
    std::string serviceName = std::string(IModule::descriptor) + "/" + serviceInstance;

    ndk::SpAIBinder binder(AServiceManager_waitForService(serviceName.c_str()));
    std::shared_ptr<IModule> module = IModule::fromBinder(binder);
    if (module == nullptr) {
        ALOGE("%s fromBinder %s failed", __func__, serviceName.c_str());
        return NO_INIT;
    }

    *device = sp<MTKDeviceHalAidl>::make(std::string(serviceInstance), module);
    return OK;
}

MTKDeviceHalAidl::MTKDeviceHalAidl(const std::string& moduleName,
                                   const std::shared_ptr<IModule>& module)
    : mTag("MTKDeviceHalAidl"), mModuleName(moduleName), mModule(module) {
    (void)mTag;
    (void)mModuleName;
}

status_t MTKDeviceHalAidl::setParameters(const String8& kvPairs) {
    if (mModule == nullptr) {
        return NO_INIT;
    }
    ALOGD("%s(), kvPairs = %s", __func__, kvPairs.c_str());
    VendorParameter param;
    param.id = kvPairs.c_str();
    std::vector<VendorParameter> vendorParams{param};
    (void)mModule->setVendorParameters(vendorParams, false);
    return OK;
}

status_t MTKDeviceHalAidl::getParameters(const String8& keys, String8* values) {
    if (mModule == nullptr) {
        return NO_INIT;
    }
    if (values == nullptr) {
        return BAD_VALUE;
    }
    AudioParameter requestParams(keys);
    AudioParameter replyParams;
    (void)requestParams;
    (void)replyParams;
    std::vector<std::string> ids{std::string(keys.c_str())};
    std::vector<VendorParameter> result;
    (void)mModule->getVendorParameters(ids, &result);
    if (result.empty()) {
        return BAD_VALUE;
    }
    values->setTo(String8(result[0].id.c_str()));
    ALOGD("%s(), keys = %s, value = %s", __func__, keys.c_str(), values->c_str());
    return OK;
}

}  // namespace android
