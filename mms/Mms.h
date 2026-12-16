/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "DpFramework.h"
#include "MmsAidl.h"

#include <pthread.h>

namespace aidl::vendor::mediatek::hardware::mms {

class Mms : public BnMms {
  public:
    Mms();
    ~Mms() override;

    ::ndk::ScopedAStatus BlitStream(const MDPParam& mdpparam) override;
    ::ndk::ScopedAStatus BlitStreamAUX(const HwMDPParamAUX& mdpparam) override;
    ::ndk::ScopedAStatus BlitStreamFD(const MDPParamFD& mdpparam) override;
    ::ndk::ScopedAStatus BlitStreamSF(const HwMDPParamAUX& mdpparam,
                                      const DpPqConfig& pqconfig) override;
    ::ndk::ScopedAStatus copybit(const HwCopybitParam& copybitparam) override;
    ::ndk::ScopedAStatus copybitprofile(const HwCopybitParamProfile& copybitparam) override;
    ::ndk::ScopedAStatus getCopybitDefaultOutFormat(int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus getCopybitOutUsage(int32_t usage, int32_t* _aidl_return) override;
    ::ndk::ScopedAStatus get_mdp_stream_instance() override;
    ::ndk::ScopedAStatus isCopybitSupportedOutFormat(int32_t format, bool* _aidl_return) override;
    ::ndk::ScopedAStatus jpegCloseClient() override;
    ::ndk::ScopedAStatus jpegOpenClient(int32_t width, int32_t height) override;
    ::ndk::ScopedAStatus jpegencode(const HwJpegEncoderConfig& cfg,
                                    parcelable_getEncodeRes* _aidl_return) override;
    ::ndk::ScopedAStatus mdp_run(const HwMDPParam& mdpparam) override;
    ::ndk::ScopedAStatus mdp_stream_run(const HwMdpStreamParam& mdpparam) override;
    ::ndk::ScopedAStatus query_multiport_support(int32_t param) override;
    ::ndk::ScopedAStatus release_mdp_stream_instance(int32_t instance) override;

  private:
    ::ndk::ScopedAStatus runAsyncBlitLocked(const HwMDPParamAUX& mdpparam,
                                            const DpPqConfig& pqconfig, bool mapHalFormat);

    pthread_mutex_t mLock;
    DpAsyncBlitStream* mAsyncBlitStream;
};

}  // namespace aidl::vendor::mediatek::hardware::mms
