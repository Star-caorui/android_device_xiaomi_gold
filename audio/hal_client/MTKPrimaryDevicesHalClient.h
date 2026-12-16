/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <memory>
#include <pthread.h>
#include <string>

#include <aidl/android/hardware/audio/core/IModule.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <utils/String8.h>

namespace android {

class MTKDeviceHalInterface : public RefBase {
  public:
    virtual status_t setParameters(const String8& kvPairs) = 0;
    virtual status_t getParameters(const String8& keys, String8* values) = 0;

  protected:
    ~MTKDeviceHalInterface() override = default;
};

class MTKDevicesFactoryHalInterface : public RefBase {
  public:
    static sp<MTKDevicesFactoryHalInterface> create_aidl();

    virtual status_t openDevice(const char* name, sp<MTKDeviceHalInterface>* device) = 0;

  protected:
    ~MTKDevicesFactoryHalInterface() override = default;
};

class MTKDeviceHalAidl : public MTKDeviceHalInterface {
  public:
    MTKDeviceHalAidl(
            const std::string& moduleName,
            const std::shared_ptr<::aidl::android::hardware::audio::core::IModule>& module);

    status_t setParameters(const String8& kvPairs) override;
    status_t getParameters(const String8& keys, String8* values) override;

  private:
    ~MTKDeviceHalAidl() override = default;

    const std::string mTag;
    const std::string mModuleName;
    std::shared_ptr<::aidl::android::hardware::audio::core::IModule> mModule;
};

class MTKDevicesFactoryHalAidl : public MTKDevicesFactoryHalInterface {
  public:
    MTKDevicesFactoryHalAidl() = default;

    status_t openDevice(const char* name, sp<MTKDeviceHalInterface>* device) override;

  private:
    ~MTKDevicesFactoryHalAidl() override = default;
};

class MTKPrimaryDevicesHalClient {
  public:
    static MTKPrimaryDevicesHalClient* getInstance();
    static status_t destroyInstance();

    virtual status_t setParameters(const String8& kvPairs) = 0;
    virtual String8 getParameters(const String8& keys) = 0;
    virtual ~MTKPrimaryDevicesHalClient() = default;
};

class MTKPrimaryDevicesHalClientImpl : public MTKPrimaryDevicesHalClient {
  public:
    MTKPrimaryDevicesHalClientImpl();
    ~MTKPrimaryDevicesHalClientImpl() override;

    status_t setParameters(const String8& kvPairs) override;
    String8 getParameters(const String8& keys) override;

  private:
    pthread_mutex_t mLock;
    sp<MTKDeviceHalInterface> mPrimaryDev;
    sp<MTKDevicesFactoryHalInterface> mDevicesFactory;
};

}  // namespace android
