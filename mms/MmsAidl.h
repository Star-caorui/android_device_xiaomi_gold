/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/common/NativeHandle.h>
#include <android/binder_auto_utils.h>
#include <android/binder_interface_utils.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aidl::vendor::mediatek::hardware::mms {

enum class MMS_MEDIA_TYPE_ENUM : int32_t {
    MMS_MEDIA_UNKNOWN = 0,
    MMS_MEDIA_VIDEO = 1,
    MMS_MEDIA_PICTURE = 2,
    MMS_MEDIA_ISP_PREVIEW = 3,
    MMS_MEDIA_VIDEO_CODEC = 4,
    MMS_MEDIA_ISP_CAPTURE = 5,
};

enum class MMS_PROFILE_ENUM : int32_t {
    MMS_PROFILE_BT601 = 0,
    MMS_PROFILE_BT709 = 1,
    MMS_PROFILE_JPEG = 2,
    MMS_PROFILE_FULL_BT601 = 2,
    MMS_PROFILE_BT2020 = 3,
    MMS_PROFILE_FULL_BT709 = 4,
    MMS_PROFILE_FULL_BT2020 = 5,
};

class DpRect {
  public:
    int32_t x = 0;
    int32_t sub_x = 0;
    int32_t y = 0;
    int32_t sub_y = 0;
    int32_t w = 0;
    int32_t h = 0;
};

class DpPqParam {
  public:
    int32_t enable = 0;
    MMS_MEDIA_TYPE_ENUM scenario = MMS_MEDIA_TYPE_ENUM::MMS_MEDIA_UNKNOWN;
    int32_t iso = 0;
};

class DpPqParamVideo {
  public:
    int32_t enable = 0;
    int32_t portId = 0;
    int32_t id = 0;
    int32_t timeStamp = 0;
    int32_t dispId = 0;
    int32_t isHDR2SDR = 0;
    int32_t isThumbnail = 0;
    int32_t videoScenario = 0;
    int32_t userScenario = 0;
    ::aidl::android::hardware::common::NativeHandle grallocExtraHandle;
    int32_t paramTable = 0;
};

class DpPqConfig {
  public:
    int32_t scenario = 0;
    int32_t srcGamut = 0;
    int32_t dstGamut = 0;
    std::array<DpPqParamVideo, 2> pqParam{};
};

class HwCopybitParam {
  public:
    int32_t rotation = 0;
    bool flipMirror = false;
    int32_t inputWidth = 0;
    int32_t inputHeight = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    std::array<int32_t, 3> src_sizeList{};
    int32_t inputFormat = 0;
    ::aidl::android::hardware::common::NativeHandle inputHandle;
    int32_t outputWidth = 0;
    int32_t outputHeight = 0;
    int32_t dst_yPitch = 0;
    int32_t dst_uvPitch = 0;
    std::array<int32_t, 3> dst_sizeList{};
    int32_t outputFormat = 0;
    ::aidl::android::hardware::common::NativeHandle outputHandle;
};

class HwCopybitParamProfile {
  public:
    int32_t rotation = 0;
    bool flipMirror = false;
    int32_t inputWidth = 0;
    int32_t inputHeight = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    std::array<int32_t, 3> src_sizeList{};
    int32_t inputFormat = 0;
    MMS_PROFILE_ENUM src_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    ::aidl::android::hardware::common::NativeHandle inputHandle;
    int32_t outputWidth = 0;
    int32_t outputHeight = 0;
    int32_t dst_yPitch = 0;
    int32_t dst_uvPitch = 0;
    std::array<int32_t, 3> dst_sizeList{};
    int32_t outputFormat = 0;
    MMS_PROFILE_ENUM dst_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    ::aidl::android::hardware::common::NativeHandle outputHandle;
};

class HwJpegEncoderConfig {
  public:
    int32_t width = 0;
    int32_t height = 0;
    int32_t level = 0;
    int32_t format = 0;
    int32_t rotation = 0;
    int32_t tile = 0;
    ::aidl::android::hardware::common::NativeHandle input;
    ::aidl::android::hardware::common::NativeHandle output;
};

class parcelable_getEncodeRes {
  public:
    int64_t size = 0;
    int32_t result = 0;
};

class HwMDPParam {
  public:
    int32_t src_width = 0;
    int32_t src_height = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    int32_t src_format = 0;
    int32_t src_profile = 0;
    int32_t src_field = 0;
    DpRect src_rect;
    std::array<int64_t, 3> src_VAList{};
    std::array<int32_t, 3> src_MVAList{};
    std::array<int32_t, 3> src_sizeList{};
    int32_t src_planeNumber = 0;
    int32_t dst_width = 0;
    int32_t dst_height = 0;
    int32_t dst_yPitch = 0;
    int32_t dst_uvPitch = 0;
    int32_t dst_format = 0;
    int32_t dst_profile = 0;
    int32_t dst_field = 0;
    DpRect dst_rect;
    std::array<int64_t, 3> dst_VAList{};
    std::array<int32_t, 3> dst_MVAList{};
    std::array<int32_t, 3> dst_sizeList{};
    int32_t dst_planeNumber = 0;
    int32_t pid = 0;
    int32_t rotation = 0;
    int32_t flip = 0;
};

class MDPParam {
  public:
    int32_t src_width = 0;
    int32_t src_height = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    int32_t src_format = 0;
    MMS_PROFILE_ENUM src_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t src_field = 0;
    DpRect src_rect;
    std::array<int64_t, 3> src_VAList{};
    std::array<int32_t, 3> src_MVAList{};
    std::array<int32_t, 3> src_sizeList{};
    int32_t src_planeNumber = 0;
    int32_t dst_width = 0;
    int32_t dst_height = 0;
    int32_t dst_yPitch = 0;
    int32_t dst_uvPitch = 0;
    int32_t dst_format = 0;
    MMS_PROFILE_ENUM dst_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t dst_field = 0;
    DpRect dst_rect;
    std::array<int64_t, 3> dst_VAList{};
    std::array<int32_t, 3> dst_MVAList{};
    std::array<int32_t, 3> dst_sizeList{};
    int32_t dst_planeNumber = 0;
    int32_t pid = 0;
    int32_t rotation = 0;
    int32_t flip = 0;
    DpPqParam pq_param;
};

class MDPParamFD {
  public:
    int32_t src_width = 0;
    int32_t src_height = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    int32_t src_format = 0;
    MMS_PROFILE_ENUM src_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t src_field = 0;
    DpRect src_rect;
    std::array<int64_t, 3> src_VAList{};
    std::array<int32_t, 3> src_MVAList{};
    ::aidl::android::hardware::common::NativeHandle inputHandle;
    std::array<int32_t, 3> src_sizeList{};
    int32_t src_planeNumber = 0;
    int32_t dst_width = 0;
    int32_t dst_height = 0;
    int32_t dst_yPitch = 0;
    int32_t dst_uvPitch = 0;
    int32_t dst_format = 0;
    MMS_PROFILE_ENUM dst_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t dst_field = 0;
    DpRect dst_rect;
    std::array<int64_t, 3> dst_VAList{};
    std::array<int32_t, 3> dst_MVAList{};
    ::aidl::android::hardware::common::NativeHandle outputHandle;
    std::array<int32_t, 3> dst_sizeList{};
    int32_t dst_planeNumber = 0;
    int32_t pid = 0;
    int32_t rotation = 0;
    int32_t flip = 0;
    DpPqParam pq_param;
};

class HwMDPParamAUX {
  public:
    class Timeval_t {
      public:
        int64_t sec = 0;
        int64_t usec = 0;
    };

    int32_t src_width = 0;
    int32_t src_height = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    int32_t src_format = 0;
    int32_t src_compressed = 0;
    MMS_PROFILE_ENUM src_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t src_field = 0;
    DpRect src_rect;
    std::array<int64_t, 3> src_VAList{};
    std::array<int32_t, 3> src_MVAList{};
    ::aidl::android::hardware::common::NativeHandle inputHandle;
    std::array<int32_t, 3> src_sizeList{};
    int32_t src_planeNumber = 0;
    int32_t dst_width = 0;
    int32_t dst_height = 0;
    int32_t dst_yPitch = 0;
    int32_t dst_uvPitch = 0;
    int32_t dst_format = 0;
    int32_t dst_compressed = 0;
    MMS_PROFILE_ENUM dst_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t dst_field = 0;
    DpRect dst_rect;
    std::array<int64_t, 3> dst_VAList{};
    std::array<int32_t, 3> dst_MVAList{};
    ::aidl::android::hardware::common::NativeHandle outputHandle;
    std::array<int32_t, 3> dst_sizeList{};
    int32_t dst_planeNumber = 0;
    int32_t pid = 0;
    int32_t user_id = 0;
    int32_t rotation = 0;
    int32_t flip = 0;
    int32_t transform = 0;
    DpPqParam pq_param;
    Timeval_t end_time;
};

class HwMdpStreamParam {
  public:
    class Timeval_t {
      public:
        int64_t sec = 0;
        int64_t usec = 0;
    };

    int32_t instance = 0;
    int32_t src_width = 0;
    int32_t src_height = 0;
    int32_t src_yPitch = 0;
    int32_t src_uvPitch = 0;
    int32_t src_format = 0;
    int32_t src_compressed = 0;
    MMS_PROFILE_ENUM src_profile = MMS_PROFILE_ENUM::MMS_PROFILE_BT601;
    int32_t src_field = 0;
    std::array<DpRect, 2> src_rect{};
    ::aidl::android::hardware::common::NativeHandle inputHandle;
    std::array<int64_t, 3> src_VAList{};
    std::array<int32_t, 3> src_MVAList{};
    std::array<int32_t, 3> src_sizeList{};
    int32_t src_planeNumber = 0;
    int32_t src_fence = 0;
    std::array<int32_t, 2> dst_enabled{};
    std::array<int32_t, 2> dst_width{};
    std::array<int32_t, 2> dst_height{};
    std::array<int32_t, 2> dst_yPitch{};
    std::array<int32_t, 2> dst_uvPitch{};
    std::array<int32_t, 2> dst_format{};
    std::array<MMS_PROFILE_ENUM, 2> dst_profile{};
    std::array<int32_t, 2> dst_field{};
    std::array<DpRect, 2> dst_rect{};
    std::array<::aidl::android::hardware::common::NativeHandle, 2> outputHandle{};
    std::array<std::array<int64_t, 3>, 2> dst_VAList{};
    std::array<std::array<int32_t, 3>, 2> dst_MVAList{};
    std::array<std::array<int32_t, 3>, 2> dst_sizeList{};
    std::array<int32_t, 2> dst_planeNumber{};
    int32_t pid = 0;
    int32_t user_id = 0;
    std::array<int32_t, 2> rotation{};
    std::array<int32_t, 2> flip{};
    std::array<int32_t, 2> transform{};
    std::array<DpPqParam, 2> pq_param{};
    Timeval_t end_time;
    int32_t dst_compressed = 0;
};

#if defined(__LP64__)
static_assert(sizeof(DpRect) == 0x18);
static_assert(sizeof(DpPqParam) == 0x0c);
static_assert(sizeof(DpPqParamVideo) == 0x60);
static_assert(offsetof(DpPqParamVideo, grallocExtraHandle) == 0x28);
static_assert(offsetof(DpPqParamVideo, paramTable) == 0x58);
static_assert(sizeof(DpPqConfig) == 0xd0);
static_assert(offsetof(DpPqConfig, pqParam) == 0x10);
static_assert(sizeof(HwCopybitParam) == 0xa8);
static_assert(offsetof(HwCopybitParam, inputHandle) == 0x28);
static_assert(offsetof(HwCopybitParam, outputHandle) == 0x78);
static_assert(sizeof(HwCopybitParamProfile) == 0xb8);
static_assert(offsetof(HwCopybitParamProfile, inputHandle) == 0x30);
static_assert(offsetof(HwCopybitParamProfile, outputHandle) == 0x88);
static_assert(sizeof(HwJpegEncoderConfig) == 0x78);
static_assert(sizeof(parcelable_getEncodeRes) == 0x10);
static_assert(sizeof(HwMDPParam) == 0xe0);
static_assert(offsetof(HwMDPParam, pid) == 0xd4);
static_assert(sizeof(MDPParam) == 0xf0);
static_assert(offsetof(MDPParam, pq_param) == 0xe0);
static_assert(sizeof(MDPParamFD) == 0x158);
static_assert(offsetof(MDPParamFD, inputHandle) == 0x60);
static_assert(offsetof(MDPParamFD, outputHandle) == 0x100);
static_assert(offsetof(MDPParamFD, pq_param) == 0x14c);
static_assert(sizeof(HwMDPParamAUX) == 0x170);
static_assert(offsetof(HwMDPParamAUX, inputHandle) == 0x60);
static_assert(offsetof(HwMDPParamAUX, outputHandle) == 0x100);
static_assert(offsetof(HwMDPParamAUX, user_id) == 0x144);
static_assert(offsetof(HwMDPParamAUX, transform) == 0x150);
static_assert(offsetof(HwMDPParamAUX, pq_param) == 0x154);
static_assert(offsetof(HwMDPParamAUX, end_time) == 0x160);
static_assert(sizeof(HwMdpStreamParam) == 0x248);
#endif

class IMms : public ::ndk::ICInterface {
  public:
    static const char* descriptor;

    IMms();
    ~IMms() override;

    static constexpr int32_t version = 1;
    static inline const std::string hash = "1ffc9794a82b8cf15ecfae9e21f77fc85a7b8424";

    virtual ::ndk::ScopedAStatus BlitStream(const MDPParam& in_mdpparam) = 0;
    virtual ::ndk::ScopedAStatus BlitStreamAUX(const HwMDPParamAUX& in_mdpparam) = 0;
    virtual ::ndk::ScopedAStatus BlitStreamFD(const MDPParamFD& in_mdpparam) = 0;
    virtual ::ndk::ScopedAStatus BlitStreamSF(const HwMDPParamAUX& in_mdpparam,
                                              const DpPqConfig& in_pqconfig) = 0;
    virtual ::ndk::ScopedAStatus copybit(const HwCopybitParam& in_copybitparam) = 0;
    virtual ::ndk::ScopedAStatus copybitprofile(const HwCopybitParamProfile& in_copybitparam) = 0;
    virtual ::ndk::ScopedAStatus getCopybitDefaultOutFormat(int32_t* _aidl_return) = 0;
    virtual ::ndk::ScopedAStatus getCopybitOutUsage(int32_t in_usage, int32_t* _aidl_return) = 0;
    virtual ::ndk::ScopedAStatus get_mdp_stream_instance() = 0;
    virtual ::ndk::ScopedAStatus isCopybitSupportedOutFormat(int32_t in_format,
                                                             bool* _aidl_return) = 0;
    virtual ::ndk::ScopedAStatus jpegCloseClient() = 0;
    virtual ::ndk::ScopedAStatus jpegOpenClient(int32_t in_width, int32_t in_height) = 0;
    virtual ::ndk::ScopedAStatus jpegencode(const HwJpegEncoderConfig& in_cfg,
                                            parcelable_getEncodeRes* _aidl_return) = 0;
    virtual ::ndk::ScopedAStatus mdp_run(const HwMDPParam& in_mdpparam) = 0;
    virtual ::ndk::ScopedAStatus mdp_stream_run(const HwMdpStreamParam& in_mdpparam) = 0;
    virtual ::ndk::ScopedAStatus query_multiport_support(int32_t in_param) = 0;
    virtual ::ndk::ScopedAStatus release_mdp_stream_instance(int32_t in_instance) = 0;
    virtual ::ndk::ScopedAStatus getInterfaceVersion(int32_t* _aidl_return) = 0;
    virtual ::ndk::ScopedAStatus getInterfaceHash(std::string* _aidl_return) = 0;
};

class BnMms : public ::ndk::BnCInterface<IMms> {
  public:
    BnMms();
    ~BnMms() override;

    ::ndk::ScopedAStatus getInterfaceVersion(int32_t* _aidl_return) final;
    ::ndk::ScopedAStatus getInterfaceHash(std::string* _aidl_return) final;

  protected:
    ::ndk::SpAIBinder createBinder() override;
};

#if defined(__LP64__)
static_assert(sizeof(BnMms) == 0x50, "BnMms size must match vendor.mediatek.hardware.mms-V1-ndk.so");
#endif

}  // namespace aidl::vendor::mediatek::hardware::mms
