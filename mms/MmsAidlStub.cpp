/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "MmsAidl.h"

namespace aidl::vendor::mediatek::hardware::mms {

const char* IMms::descriptor = "vendor.mediatek.hardware.mms.IMms";

IMms::IMms() = default;
IMms::~IMms() = default;

BnMms::BnMms() = default;
BnMms::~BnMms() = default;

::ndk::ScopedAStatus BnMms::getInterfaceVersion(int32_t* _aidl_return) {
    *_aidl_return = IMms::version;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus BnMms::getInterfaceHash(std::string* _aidl_return) {
    *_aidl_return = IMms::hash;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::SpAIBinder BnMms::createBinder() {
    return ::ndk::SpAIBinder();
}

}  // namespace aidl::vendor::mediatek::hardware::mms
