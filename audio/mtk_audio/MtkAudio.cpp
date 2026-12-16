/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "MtkAudio"

#include "MtkAudio.h"

#include <cstdio>
#include <dlfcn.h>
#include <mutex>
#include <string>
#include <unistd.h>

#include <android-base/logging.h>
#include <cutils/properties.h>
#include <utils/Vector.h>

namespace aidl::vendor::mediatek::hardware::audio {

void* gAudioHwHandle = nullptr;
AudioMTKHardwareInterface* gAudioMTKHardware = nullptr;

namespace {

using CreateMTKAudioHardwareFn = AudioMTKHardwareInterface* (*)();

std::mutex gAudioHalLock;
::android::Vector<::android::sp<MtkAudio>> gMtkAudioVector;

void openAudioHalLocked() {
    if (gAudioHwHandle != nullptr) {
        return;
    }

    char platform[PROPERTY_VALUE_MAX]{};
    char resolvedPath[256]{};
    bool found = false;

    if (property_get("ro.board.platform", platform, nullptr) > 0) {
        const char* dirs[] = {"/vendor/lib64/hw", "/system/lib64/hw"};
        for (const char* dir : dirs) {
            snprintf(resolvedPath, sizeof(resolvedPath), "%s/audio.primary.%s.so", dir, platform);
            if (access(resolvedPath, R_OK) == 0) {
                found = true;
                break;
            }
        }
    }

    if (!found) {
        const char* fallbackDirs[] = {"/vendor/lib64/hw", "/system/lib64/hw"};
        for (const char* dir : fallbackDirs) {
            snprintf(resolvedPath, sizeof(resolvedPath), "%s/audio.primary.default.so", dir);
            if (access(resolvedPath, R_OK) == 0) {
                break;
            }
        }
    }

    LOG(DEBUG) << "openAudioHal(): Load path = " << resolvedPath;
    dlerror();
    gAudioHwHandle = dlopen(resolvedPath, RTLD_NOW);
    const char* err = dlerror();
    if (err != nullptr) {
        LOG(ERROR) << "openAudioHal(): dlerror = " << err;
    }
    if (gAudioHwHandle == nullptr) {
        LOG(ERROR) << "openAudioHal(): -DL open gAudioHwHandle path = [" << resolvedPath << "] fail";
        return;
    }

    auto createFn = reinterpret_cast<CreateMTKAudioHardwareFn>(
            dlsym(gAudioHwHandle, "createMTKAudioHardware"));
    LOG(DEBUG) << "openAudioHal(): func1 = " << (createFn != nullptr);
    if (createFn == nullptr) {
        LOG(ERROR) << "openAudioHal(): -dlsym createMTKAudioHardware fail";
        dlclose(gAudioHwHandle);
        gAudioHwHandle = nullptr;
        return;
    }

    gAudioMTKHardware = createFn();
    LOG(DEBUG) << "openAudioHal(): dlopen success gAudioMTKHardware";
}

}  // namespace

MtkAudio::MtkAudio() {
    LOG(DEBUG) << "MtkAudio";
}

MtkAudio::~MtkAudio() {
    LOG(DEBUG) << "~MtkAudio";
    std::lock_guard<std::mutex> lock(gAudioHalLock);
    if (gAudioHwHandle != nullptr) {
        dlclose(gAudioHwHandle);
        gAudioHwHandle = nullptr;
        gAudioMTKHardware = nullptr;
    }
}

int MtkAudio::audioParameterChangedCallback(const char* param, void* cookie) {
    if (param == nullptr || cookie == nullptr) {
        return ::android::BAD_VALUE;
    }

    std::vector<std::shared_ptr<IAudioParameterChangedCallback>> callbacks;
    {
        std::lock_guard<std::mutex> lock(gAudioHalLock);
        ::android::wp<MtkAudio> weakSelf(static_cast<MtkAudio*>(cookie));
        ::android::sp<MtkAudio> self = weakSelf.promote();
        if (self == nullptr) {
            return ::android::BAD_VALUE;
        }

        const size_t count = self->mAudioParameterChangedCallbackVector.size();
        LOG(DEBUG) << "audioParameterChangedCallback(): audioType = " << param
                   << ", cookie = " << cookie
                   << " mAudioParameterChangedCallbackVector.size = " << count;
        callbacks.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            callbacks.push_back(self->mAudioParameterChangedCallbackVector.valueAt(i));
        }
    }

    const std::string kvPairs(param);
    for (size_t i = 0; i < callbacks.size(); ++i) {
        if (callbacks[i] == nullptr) {
            LOG(DEBUG) << "audioParameterChangedCallback(): NULL, index = " << i;
            return ::android::BAD_VALUE;
        }
        (void)callbacks[i]->audioParameterChangedCallback(kvPairs);
    }
    return ::android::OK;
}

ndk::ScopedAStatus MtkAudio::setAudioParameterChangedCallback(
        const std::shared_ptr<IAudioParameterChangedCallback>& in_callback, int32_t in_callbackKey,
        Result* _aidl_return) {
    std::lock_guard<std::mutex> lock(gAudioHalLock);
    LOG(DEBUG) << "setAudioParameterChangedCallback(): callback = " << in_callback.get();

    openAudioHalLocked();
    if (in_callback == nullptr) {
        LOG(WARNING) << "setAudioParameterChangedCallback(): callback == NULL, return "
                        "Result::INVALID_ARGUMENTS";
        *_aidl_return = Result::INVALID_ARGUMENTS;
        return ndk::ScopedAStatus::ok();
    }
    if (gAudioMTKHardware == nullptr) {
        *_aidl_return = Result::NOT_INITIALIZED;
        return ndk::ScopedAStatus::ok();
    }

    Result retVal = Result::OK;
    ::android::status_t status = gAudioMTKHardware->setAudioParameterChangedCallback(
            &MtkAudio::audioParameterChangedCallback, this);
    if (status != ::android::OK) {
        LOG(ERROR) << "setAudioParameterChangedCallback(): result != 0, result = " << status;
        retVal = Result::ERROR;
    }

    bool matched = false;
    for (size_t i = 0; i < gMtkAudioVector.size(); ++i) {
        if (gMtkAudioVector[i].get() == this) {
            matched = true;
            LOG(DEBUG) << "setAudioParameterChangedCallback(): Find matched MtkAudio sp! cur size "
                          "= "
                       << gMtkAudioVector.size();
            break;
        }
    }
    if (!matched) {
        gMtkAudioVector.push_back(this);
    }

    const auto key = static_cast<uint32_t>(in_callbackKey);
    ssize_t idx = mAudioParameterChangedCallbackVector.indexOfKey(key);
    if (idx >= 0) {
        LOG(DEBUG) << "setAudioParameterChangedCallback(): Find old one, cbkKey = "
                   << in_callbackKey << ", index = " << idx;
        mAudioParameterChangedCallbackVector.removeItem(key);
    }
    mAudioParameterChangedCallbackVector.add(key, in_callback);

    *_aidl_return = retVal;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus MtkAudio::clearAudioParameterChangedCallback(int32_t in_callbackKey,
                                                                Result* _aidl_return) {
    std::lock_guard<std::mutex> lock(gAudioHalLock);
    openAudioHalLocked();

    const auto key = static_cast<uint32_t>(in_callbackKey);
    ssize_t idx = mAudioParameterChangedCallbackVector.indexOfKey(key);
    if (idx >= 0) {
        mAudioParameterChangedCallbackVector.removeItem(key);
    } else {
        LOG(DEBUG) << "clearAudioParameterChangedCallback(): not Find, cbkKey = " << in_callbackKey;
    }

    if (gAudioMTKHardware == nullptr) {
        *_aidl_return = Result::NOT_INITIALIZED;
        return ndk::ScopedAStatus::ok();
    }

    Result retVal = Result::OK;
    if (!mAudioParameterChangedCallbackVector.isEmpty()) {
        ::android::status_t status = gAudioMTKHardware->clearAudioParameterChangedCallback(nullptr);
        if (status != ::android::OK) {
            LOG(ERROR) << "clearAudioParameterChangedCallback(): result != 0, result = " << status;
            retVal = Result::ERROR;
        }
    } else {
        ::android::status_t status = gAudioMTKHardware->clearAudioParameterChangedCallback(this);
        if (status != ::android::OK) {
            LOG(ERROR) << "clearAudioParameterChangedCallback(): result != 0, result = " << status;
            retVal = Result::ERROR;
        }
        for (size_t i = 0; i < gMtkAudioVector.size();) {
            if (gMtkAudioVector[i].get() == this) {
                LOG(DEBUG) << "clearAudioParameterChangedCallback(): Find matched device, remove "
                              "it! cur size = "
                           << gMtkAudioVector.size();
                gMtkAudioVector.removeItemsAt(i);
            } else {
                ++i;
            }
        }
    }

    *_aidl_return = retVal;
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::vendor::mediatek::hardware::audio
