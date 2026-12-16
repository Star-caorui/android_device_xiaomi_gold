/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>
#include <memory>

#include <aidl/vendor/mediatek/hardware/audio/BnMtkAudio.h>
#include <aidl/vendor/mediatek/hardware/audio/IAudioParameterChangedCallback.h>
#include <aidl/vendor/mediatek/hardware/audio/Result.h>
#include <utils/KeyedVector.h>
#include <utils/RefBase.h>

#include "AudioMTKHardwareInterface.h"

namespace aidl::vendor::mediatek::hardware::audio {

extern void* gAudioHwHandle;
extern AudioMTKHardwareInterface* gAudioMTKHardware;

class MtkAudio : public BnMtkAudio, public ::android::RefBase {
  public:
    MtkAudio();
    ~MtkAudio() override;

    static int audioParameterChangedCallback(const char* param, void* cookie);

    ndk::ScopedAStatus setAudioParameterChangedCallback(
            const std::shared_ptr<IAudioParameterChangedCallback>& in_callback,
            int32_t in_callbackKey, Result* _aidl_return) override;
    ndk::ScopedAStatus clearAudioParameterChangedCallback(int32_t in_callbackKey,
                                                          Result* _aidl_return) override;

  private:
    ::android::KeyedVector<uint32_t, std::shared_ptr<IAudioParameterChangedCallback>>
            mAudioParameterChangedCallbackVector;
};

static_assert(sizeof(MtkAudio) == 0x88,
              "MtkAudio size must match android.hardware.audio.service-aidl.mediatek malloc(0x88)");

}  // namespace aidl::vendor::mediatek::hardware::audio
