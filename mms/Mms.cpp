/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "MMServer"

#include "Mms.h"

#include <aidlcommonsupport/NativeHandle.h>
#include <log/log.h>
#include <sync/sync.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <memory>

namespace aidl::vendor::mediatek::hardware::mms {

namespace {

constexpr int32_t kHalPixelFormatRgba8888 = 0x01;
constexpr int32_t kHalPixelFormatRgbx8888 = 0x02;
constexpr int32_t kHalPixelFormatRgb888 = 0x03;
constexpr int32_t kHalPixelFormatRgb565 = 0x04;
constexpr int32_t kHalPixelFormatBgra8888 = 0x05;
constexpr int32_t kHalPixelFormatYCbCr422Sp = 0x10;
constexpr int32_t kHalPixelFormatYCrCb420Sp = 0x11;
constexpr int32_t kHalPixelFormatYCbCr422I = 0x14;
constexpr int32_t kHalPixelFormatRgba1010102 = 0x2b;

constexpr int32_t kGrallocUsageHw2D = 0x00000400;
constexpr binder_status_t kUnknownError = static_cast<binder_status_t>(0x80000000u);

struct NativeHandleDeleter {
    void operator()(native_handle_t* h) const {
        if (h != nullptr) {
            native_handle_delete(h);
        }
    }
};

using ScopedNativeHandle = std::unique_ptr<native_handle_t, NativeHandleDeleter>;

bool hasValidBufferFd(const native_handle_t* h) {
    return h != nullptr && h->numFds > 0 && h->data[0] >= 0;
}

DP_COLOR_ENUM mapColorFormat(int32_t format) {
    switch (format) {
        case kHalPixelFormatRgba8888:
        case kHalPixelFormatRgbx8888:
            return DP_COLOR_RGBA8888;
        case kHalPixelFormatRgb888:
            return DP_COLOR_RGB888;
        case kHalPixelFormatRgb565:
            return DP_COLOR_RGB565;
        case kHalPixelFormatBgra8888:
        case static_cast<int32_t>(0xffff0002u):
        case 0x101:
            return DP_COLOR_BGRA8888;
        case kHalPixelFormatYCbCr422Sp:
            return DP_COLOR_NV16;
        case kHalPixelFormatYCrCb420Sp:
        case 0x1000:
            return DP_COLOR_NV21;
        case kHalPixelFormatYCbCr422I:
        case 0x10c:
            return DP_COLOR_YUYV;
        case kHalPixelFormatRgba1010102:
            return DP_COLOR_RGBA1010102;
        case 0x10d:
        case 0x32315669:  // 'iV12'
            return DP_COLOR_I420;
        case 0x10e:
        case 0x32315659:  // 'YV12'
            return DP_COLOR_YV12;
        case 0x10f:
            return DP_COLOR_420_BLKP_UFO;
        case 0x20203859:  // 'Y8  '
            return DP_COLOR_GREY;
        case 0x7f000001:
            return DP_COLOR_420_BLKP;
        case 0x7f000002:
            return DP_COLOR_420_BLKI;
        case 0x7f000004:
            return DP_COLOR_420_BLKP_10_H;
        case 0x7f000005:
            return DP_COLOR_420_BLKP_10_V;
        case 0x7f000006:
            return DP_COLOR_420_BLKP_UFO_10_H;
        case 0x7f000007:
            return DP_COLOR_420_BLKP_UFO_10_V;
        case 0x7f000008:
            return DP_COLOR_420_BLKP_10_H_JUMP;
        case 0x7f000009:
            return DP_COLOR_420_BLKP_10_V_JUMP;
        case 0x7f00000a:
            return DP_COLOR_420_BLKP_UFO_10_H_JUMP;
        case 0x7f00000b:
            return DP_COLOR_420_BLKP_UFO_10_V_JUMP;
        case 0x7f00000c:
            return DP_COLOR_420_BLKP_UFO_AUO;
        default:
            return DP_COLOR_UNKNOWN;
    }
}

void computePlaneSizes(uint32_t sizeList[3], DP_COLOR_ENUM color, uint32_t planes, int32_t width,
                       int32_t height) {
    const uint32_t raw = static_cast<uint32_t>(color);
    const uint32_t bits = DP_COLOR_BITS_PER_PIXEL(raw);
    const uint32_t vSub = DP_COLOR_GET_V_SUBSAMPLE(raw);
    const uint32_t planeCount = DP_COLOR_GET_PLANE_COUNT(raw);
    const bool blockMode = (DP_COLOR_GET_BLOCK_MODE(raw) != 0);
    const uint32_t w = static_cast<uint32_t>(width);
    const uint32_t h = static_cast<uint32_t>(height);

    if (planes < 1 || planes > 3) {
        sizeList[0] = 0;
        return;
    }

    auto calcUvSize = [&]() -> uint32_t {
        uint32_t uvPitch = 0;
        if (blockMode && planeCount >= 2) {
            uvPitch = (bits * w) >> 8;
        } else if (planeCount == 1) {
            uvPitch = 0;
        } else {
            const uint32_t hSub = DP_COLOR_GET_H_SUBSAMPLE(raw);
            const bool isUvCoplane =
                    (!blockMode && DP_COLOR_GET_COLOR_GROUP(raw) == 1 && planeCount == 2);
            uvPitch = (((bits * w + 4) >> 3) >> hSub) << (isUvCoplane ? 1 : 0);
        }
        return uvPitch * (h >> vSub);
    };

    if (planes == 3) {
        sizeList[2] = calcUvSize();
    }
    if (planes >= 2) {
        sizeList[1] = calcUvSize();
    }

    const uint32_t yPitch = blockMode ? ((bits * w) >> 8) : ((bits * w + 4) >> 3);
    sizeList[0] = yPitch * h;
}

::DpRect toDpRect(const DpRect& r) {
    return ::DpRect(r.x, r.y, r.w, r.h, static_cast<uint32_t>(r.sub_x),
                    static_cast<uint32_t>(r.sub_y), 0, 0);
}

void populateLegacyPqParam(::DpPqParam* outPq, const DpPqParam& inPq) {
    std::memset(outPq, 0, sizeof(*outPq));
    outPq->enable = static_cast<uint32_t>(inPq.enable);
    const int32_t scenario = static_cast<int32_t>(inPq.scenario);
    if (scenario == static_cast<int32_t>(MMS_MEDIA_TYPE_ENUM::MMS_MEDIA_PICTURE)) {
        outPq->scenario = MEDIA_PICTURE;
        outPq->u.image.iso = static_cast<uint32_t>(inPq.iso);
        return;
    }

    if (scenario == static_cast<int32_t>(MMS_MEDIA_TYPE_ENUM::MMS_MEDIA_VIDEO) ||
        scenario == static_cast<int32_t>(MMS_MEDIA_TYPE_ENUM::MMS_MEDIA_ISP_PREVIEW) ||
        scenario == 0x10001 || scenario == 0x10002) {
        outPq->scenario = static_cast<uint32_t>(scenario);
    } else {
        outPq->scenario = MEDIA_UNKNOWN;
    }
    ALOGE("Mms: unexpected pq scenario = %d\n", scenario);
}

}  // namespace

Mms::Mms() : mAsyncBlitStream(nullptr) {
    pthread_mutex_init(&mLock, nullptr);
    mAsyncBlitStream = new DpAsyncBlitStream();
    mAsyncBlitStream->setUser(DP_BLIT_GPU);
    ALOGD("new mmservice\n");
}

Mms::~Mms() {
    delete mAsyncBlitStream;
    mAsyncBlitStream = nullptr;
    ALOGD("delete mmservice\n");
    pthread_mutex_destroy(&mLock);
}

::ndk::ScopedAStatus Mms::isCopybitSupportedOutFormat(int32_t format, bool* _aidl_return) {
    *_aidl_return = false;
    const DP_COLOR_ENUM dpFormat = mapColorFormat(format);
    if (dpFormat == DP_COLOR_UNKNOWN) {
        ALOGD("copybit: Not support colorformat = %d\n", format);
        return ::ndk::ScopedAStatus::fromStatus(kUnknownError);
    }

    auto blitStream = std::make_unique<DpBlitStream>();
    const bool supported =
            DpBlitStream::queryHWSupport(10, 10, 10, 10, 0, dpFormat, dpFormat, nullptr, nullptr);
    *_aidl_return = supported;
    ALOGD("copybit: Does the colorformat support? %d\n", supported);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::getCopybitDefaultOutFormat(int32_t* _aidl_return) {
    ALOGD("copybit: Default OutFormat = %d\n", kHalPixelFormatYCrCb420Sp);
    *_aidl_return = kHalPixelFormatYCrCb420Sp;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::getCopybitOutUsage(int32_t /* usage */, int32_t* _aidl_return) {
    ALOGD("copybit:  gralloc usage = GRALLOC_USAGE_HW_2D\n");
    *_aidl_return = kGrallocUsageHw2D;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::copybit(const HwCopybitParam& copybitparam) {
    const DP_COLOR_ENUM srcFormat = mapColorFormat(copybitparam.inputFormat);
    const DP_COLOR_ENUM dstFormat = mapColorFormat(copybitparam.outputFormat);
    auto blitStream = std::make_unique<DpBlitStream>();

    ALOGD("cobybit: Start\n");
    ScopedNativeHandle srcHandle(::android::makeFromAidl(copybitparam.inputHandle));
    ScopedNativeHandle dstHandle(::android::makeFromAidl(copybitparam.outputHandle));

    if (!hasValidBufferFd(srcHandle.get()) || !hasValidBufferFd(dstHandle.get())) {
        ALOGE("copybit: inputHandle:%p, outputHandle:%p\n", srcHandle.get(), dstHandle.get());
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_UNKNOWN_ERROR);
    }

    if (srcFormat == DP_COLOR_UNKNOWN || dstFormat == DP_COLOR_UNKNOWN) {
        ALOGE("copybit: Not support inputFormat = %d or outputFormat = %d \n",
              srcFormat, dstFormat);
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_INVALID_PARAX);
    }

    ALOGD("copybit: inputWidth = %d, inputHeight = %d, outputWidth = %d, outputHeight = %d\n",
          copybitparam.inputWidth, copybitparam.inputHeight, copybitparam.outputWidth,
          copybitparam.outputHeight);

    const uint32_t srcPlanes = DP_COLOR_GET_PLANE_COUNT(static_cast<uint32_t>(srcFormat));
    uint32_t srcSizes[3] = {};
    if (copybitparam.src_yPitch != 0) {
        blitStream->setSrcConfig(copybitparam.inputWidth, copybitparam.inputHeight,
                                 copybitparam.src_yPitch, copybitparam.src_uvPitch, srcFormat,
                                 DP_PROFILE_BT601, eInterlace_None, nullptr, DP_SECURE_NONE, true);
        for (size_t i = 0; i < 3; ++i) {
            srcSizes[i] = static_cast<uint32_t>(copybitparam.src_sizeList[i]);
        }
    } else {
        blitStream->setSrcConfig(copybitparam.inputWidth, copybitparam.inputHeight, srcFormat,
                                 eInterlace_None, nullptr);
        computePlaneSizes(srcSizes, srcFormat, srcPlanes, copybitparam.inputWidth,
                          copybitparam.inputHeight);
    }

    DP_STATUS_ENUM err = blitStream->setSrcBuffer(srcHandle->data[0], srcSizes, srcPlanes);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("copybit: setSrcBuffer fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }

    blitStream->setRotate(copybitparam.rotation);
    blitStream->setFlip(copybitparam.flipMirror ? 1 : 0);

    const uint32_t dstPlanes = DP_COLOR_GET_PLANE_COUNT(static_cast<uint32_t>(dstFormat));
    uint32_t dstSizes[3] = {};
    if (copybitparam.dst_yPitch != 0) {
        blitStream->setDstConfig(copybitparam.outputWidth, copybitparam.outputHeight,
                                 copybitparam.dst_yPitch, copybitparam.dst_uvPitch, dstFormat,
                                 DP_PROFILE_BT601, eInterlace_None, nullptr, DP_SECURE_NONE, true);
        for (size_t i = 0; i < 3; ++i) {
            dstSizes[i] = static_cast<uint32_t>(copybitparam.dst_sizeList[i]);
        }
    } else {
        blitStream->setDstConfig(copybitparam.outputWidth, copybitparam.outputHeight, dstFormat,
                                 eInterlace_None, nullptr);
        computePlaneSizes(dstSizes, dstFormat, dstPlanes, copybitparam.outputWidth,
                          copybitparam.outputHeight);
    }

    blitStream->setDstBuffer(dstHandle->data[0], dstSizes, dstPlanes);
    ALOGD("cobybit: Invalidate start\n");
    err = blitStream->invalidate(nullptr);
    ALOGD("cobybit: End\n");
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("copybit: Invalidate fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::copybitprofile(const HwCopybitParamProfile& copybitparam) {
    const DP_COLOR_ENUM srcFormat = mapColorFormat(copybitparam.inputFormat);
    const DP_COLOR_ENUM dstFormat = mapColorFormat(copybitparam.outputFormat);
    const auto srcProfile = static_cast<DP_PROFILE_ENUM>(copybitparam.src_profile);
    const auto dstProfile = static_cast<DP_PROFILE_ENUM>(copybitparam.dst_profile);
    auto blitStream = std::make_unique<DpBlitStream>();

    ALOGD("cobybit: Start\n");
    ScopedNativeHandle srcHandle(::android::makeFromAidl(copybitparam.inputHandle));
    ScopedNativeHandle dstHandle(::android::makeFromAidl(copybitparam.outputHandle));

    if (!hasValidBufferFd(srcHandle.get()) || !hasValidBufferFd(dstHandle.get())) {
        ALOGE("copybitprofile: inputHandle:%p, outputHandle:%p\n", srcHandle.get(),
              dstHandle.get());
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_UNKNOWN_ERROR);
    }

    if (srcFormat == DP_COLOR_UNKNOWN || dstFormat == DP_COLOR_UNKNOWN) {
        ALOGE("copybit: Not support inputFormat = %d or outputFormat = %d \n",
              srcFormat, dstFormat);
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_INVALID_PARAX);
    }

    ALOGD("copybit: inputWidth = %d, inputHeight = %d, outputWidth = %d, outputHeight = %d\n",
          copybitparam.inputWidth, copybitparam.inputHeight, copybitparam.outputWidth,
          copybitparam.outputHeight);

    const uint32_t srcPlanes = DP_COLOR_GET_PLANE_COUNT(static_cast<uint32_t>(srcFormat));
    uint32_t srcSizes[3] = {};
    if (copybitparam.src_yPitch != 0) {
        blitStream->setSrcConfig(copybitparam.inputWidth, copybitparam.inputHeight,
                                 copybitparam.src_yPitch, copybitparam.src_uvPitch, srcFormat,
                                 srcProfile, eInterlace_None, nullptr, DP_SECURE_NONE, true);
        for (size_t i = 0; i < 3; ++i) {
            srcSizes[i] = static_cast<uint32_t>(copybitparam.src_sizeList[i]);
        }
    } else {
        blitStream->setSrcConfig(copybitparam.inputWidth, copybitparam.inputHeight, srcFormat,
                                 eInterlace_None, nullptr);
        computePlaneSizes(srcSizes, srcFormat, srcPlanes, copybitparam.inputWidth,
                          copybitparam.inputHeight);
    }

    DP_STATUS_ENUM err = blitStream->setSrcBuffer(srcHandle->data[0], srcSizes, srcPlanes);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("copybit: setSrcBuffer fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }

    blitStream->setRotate(copybitparam.rotation);
    blitStream->setFlip(copybitparam.flipMirror ? 1 : 0);

    const uint32_t dstPlanes = DP_COLOR_GET_PLANE_COUNT(static_cast<uint32_t>(dstFormat));
    uint32_t dstSizes[3] = {};
    if (copybitparam.dst_yPitch != 0) {
        blitStream->setDstConfig(copybitparam.outputWidth, copybitparam.outputHeight,
                                 copybitparam.dst_yPitch, copybitparam.dst_uvPitch, dstFormat,
                                 dstProfile, eInterlace_None, nullptr, DP_SECURE_NONE, true);
        for (size_t i = 0; i < 3; ++i) {
            dstSizes[i] = static_cast<uint32_t>(copybitparam.dst_sizeList[i]);
        }
    } else {
        blitStream->setDstConfig(copybitparam.outputWidth, copybitparam.outputHeight, dstFormat,
                                 eInterlace_None, nullptr);
        computePlaneSizes(dstSizes, dstFormat, dstPlanes, copybitparam.outputWidth,
                          copybitparam.outputHeight);
    }

    blitStream->setDstBuffer(dstHandle->data[0], dstSizes, dstPlanes);
    ALOGD("cobybit: Invalidate start\n");
    struct timeval tv{};
    gettimeofday(&tv, nullptr);
    err = blitStream->invalidate(&tv);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("copybit: Invalidate fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }
    ALOGD("cobybit: End\n");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::jpegencode(const HwJpegEncoderConfig& /* cfg */,
                                     parcelable_getEncodeRes* _aidl_return) {
    _aidl_return->size = 0;
    _aidl_return->result = 1;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::jpegOpenClient(int32_t /* width */, int32_t /* height */) {
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::jpegCloseClient() {
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::mdp_run(const HwMDPParam& mdpparam) {
    auto blitStream = std::make_unique<DpBlitStream>();
    if (mdpparam.pid != 0) {
        ALOGE("Mms: not support alloc mva by va\n");
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_INVALID_PARAX);
    }

    ::DpRect srcRect = toDpRect(mdpparam.src_rect);
    ::DpRect dstRect = toDpRect(mdpparam.dst_rect);
    const auto srcFormat = static_cast<DP_COLOR_ENUM>(mdpparam.src_format);
    const auto dstFormat = static_cast<DP_COLOR_ENUM>(mdpparam.dst_format);

    if (mdpparam.src_yPitch != 0) {
        blitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, mdpparam.src_yPitch,
                                 mdpparam.src_uvPitch, srcFormat, DP_PROFILE_BT601,
                                 eInterlace_None, &srcRect, DP_SECURE_NONE, true);
    } else {
        blitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, srcFormat,
                                 eInterlace_None, &srcRect);
    }

    void* srcMva[3] = {
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.src_MVAList[0]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.src_MVAList[1]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.src_MVAList[2]))),
    };
    uint32_t srcSizes[3] = {
            static_cast<uint32_t>(mdpparam.src_sizeList[0]),
            static_cast<uint32_t>(mdpparam.src_sizeList[1]),
            static_cast<uint32_t>(mdpparam.src_sizeList[2]),
    };

    DP_STATUS_ENUM err = blitStream->setSrcBuffer(
            nullptr, srcMva, srcSizes, static_cast<uint32_t>(mdpparam.src_planeNumber));
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: setSrcBuffer fail with error = %d\n", err);
    }

    if (mdpparam.dst_yPitch != 0) {
        blitStream->setDstConfig(mdpparam.dst_width, mdpparam.dst_height, mdpparam.dst_yPitch,
                                 mdpparam.dst_uvPitch, dstFormat, DP_PROFILE_BT601,
                                 eInterlace_None, &dstRect, DP_SECURE_NONE, true);
    } else {
        blitStream->setDstConfig(mdpparam.dst_width, mdpparam.dst_height, dstFormat,
                                 eInterlace_None, &dstRect);
    }

    void* dstMva[3] = {
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.dst_MVAList[0]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.dst_MVAList[1]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.dst_MVAList[2]))),
    };
    uint32_t dstSizes[3] = {
            static_cast<uint32_t>(mdpparam.dst_sizeList[0]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[1]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[2]),
    };

    blitStream->setDstBuffer(nullptr, dstMva, dstSizes,
                             static_cast<uint32_t>(mdpparam.dst_planeNumber));
    blitStream->setRotate(mdpparam.rotation);
    blitStream->setFlip(mdpparam.flip);

    err = blitStream->invalidate(nullptr);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: Invalidate fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_UNKNOWN_ERROR);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::BlitStream(const MDPParam& mdpparam) {
    auto blitStream = std::make_unique<DpBlitStream>();
    if (mdpparam.pid != 0) {
        ALOGE("Mms: not support alloc mva by va\n");
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_INVALID_PARAX);
    }

    ::DpRect srcRect = toDpRect(mdpparam.src_rect);
    ::DpRect dstRect = toDpRect(mdpparam.dst_rect);
    const auto srcFormat = static_cast<DP_COLOR_ENUM>(mdpparam.src_format);
    const auto dstFormat = static_cast<DP_COLOR_ENUM>(mdpparam.dst_format);
    const auto srcProfile = static_cast<DP_PROFILE_ENUM>(mdpparam.src_profile);
    const auto dstProfile = static_cast<DP_PROFILE_ENUM>(mdpparam.dst_profile);

    if (mdpparam.src_yPitch != 0) {
        blitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, mdpparam.src_yPitch,
                                 mdpparam.src_uvPitch, srcFormat, srcProfile, eInterlace_None,
                                 &srcRect, DP_SECURE_NONE, true);
    } else {
        blitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, srcFormat,
                                 eInterlace_None, &srcRect);
    }

    void* srcMva[3] = {
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.src_MVAList[0]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.src_MVAList[1]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.src_MVAList[2]))),
    };
    uint32_t srcSizes[3] = {
            static_cast<uint32_t>(mdpparam.src_sizeList[0]),
            static_cast<uint32_t>(mdpparam.src_sizeList[1]),
            static_cast<uint32_t>(mdpparam.src_sizeList[2]),
    };

    DP_STATUS_ENUM err = blitStream->setSrcBuffer(
            nullptr, srcMva, srcSizes, static_cast<uint32_t>(mdpparam.src_planeNumber));
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: setSrcBuffer fail with error = %d\n", err);
    }

    if (mdpparam.dst_yPitch != 0) {
        blitStream->setDstConfig(mdpparam.dst_width, mdpparam.dst_height, mdpparam.dst_yPitch,
                                 mdpparam.dst_uvPitch, dstFormat, dstProfile, eInterlace_None,
                                 &dstRect, DP_SECURE_NONE, true);
    } else {
        blitStream->setDstConfig(mdpparam.dst_width, mdpparam.dst_height, dstFormat,
                                 eInterlace_None, &dstRect);
    }

    void* dstMva[3] = {
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.dst_MVAList[0]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.dst_MVAList[1]))),
            reinterpret_cast<void*>(static_cast<uintptr_t>(
                    static_cast<uint32_t>(mdpparam.dst_MVAList[2]))),
    };
    uint32_t dstSizes[3] = {
            static_cast<uint32_t>(mdpparam.dst_sizeList[0]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[1]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[2]),
    };

    blitStream->setDstBuffer(nullptr, dstMva, dstSizes,
                             static_cast<uint32_t>(mdpparam.dst_planeNumber));
    blitStream->setRotate(mdpparam.rotation);
    blitStream->setFlip(mdpparam.flip);

    if (mdpparam.pq_param.enable != 0) {
        ::DpPqParam dpPq{};
        populateLegacyPqParam(&dpPq, mdpparam.pq_param);
        blitStream->setPQParameter(dpPq);
    }

    err = blitStream->invalidate(nullptr);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: Invalidate fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::BlitStreamFD(const MDPParamFD& mdpparam) {
    ::DpPqParam dpPq{};
    auto blitStream = std::make_unique<DpBlitStream>();

    ScopedNativeHandle srcHandle(::android::makeFromAidl(mdpparam.inputHandle));
    ScopedNativeHandle dstHandle(::android::makeFromAidl(mdpparam.outputHandle));

    if (mdpparam.pid != 0 &&
        (!hasValidBufferFd(srcHandle.get()) || !hasValidBufferFd(dstHandle.get()))) {
        ALOGE("Mms: not support alloc mva by va\n");
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_INVALID_PARAX);
    }

    ::DpRect srcRect = toDpRect(mdpparam.src_rect);
    ::DpRect dstRect = toDpRect(mdpparam.dst_rect);
    const auto srcFormat = static_cast<DP_COLOR_ENUM>(mdpparam.src_format);
    const auto dstFormat = static_cast<DP_COLOR_ENUM>(mdpparam.dst_format);
    const auto srcProfile = static_cast<DP_PROFILE_ENUM>(mdpparam.src_profile);
    const auto dstProfile = static_cast<DP_PROFILE_ENUM>(mdpparam.dst_profile);

    if (mdpparam.src_yPitch != 0) {
        blitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, mdpparam.src_yPitch,
                                 mdpparam.src_uvPitch, srcFormat, srcProfile, eInterlace_None,
                                 &srcRect, DP_SECURE_NONE, true);
    } else {
        blitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, srcFormat,
                                 eInterlace_None, &srcRect);
    }

    uint32_t srcSizes[3] = {
            static_cast<uint32_t>(mdpparam.src_sizeList[0]),
            static_cast<uint32_t>(mdpparam.src_sizeList[1]),
            static_cast<uint32_t>(mdpparam.src_sizeList[2]),
    };

    DP_STATUS_ENUM err;
    if (hasValidBufferFd(srcHandle.get())) {
        err = blitStream->setSrcBuffer(srcHandle->data[0], srcSizes,
                                       static_cast<uint32_t>(mdpparam.src_planeNumber));
    } else {
        void* srcMva[3] = {
                reinterpret_cast<void*>(static_cast<uintptr_t>(
                        static_cast<uint32_t>(mdpparam.src_MVAList[0]))),
                reinterpret_cast<void*>(static_cast<uintptr_t>(
                        static_cast<uint32_t>(mdpparam.src_MVAList[1]))),
                reinterpret_cast<void*>(static_cast<uintptr_t>(
                        static_cast<uint32_t>(mdpparam.src_MVAList[2]))),
        };
        err = blitStream->setSrcBuffer(nullptr, srcMva, srcSizes,
                                       static_cast<uint32_t>(mdpparam.src_planeNumber));
    }
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: setSrcBuffer fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }

    if (mdpparam.dst_yPitch != 0) {
        blitStream->setDstConfig(mdpparam.dst_width, mdpparam.dst_height, mdpparam.dst_yPitch,
                                 mdpparam.dst_uvPitch, dstFormat, dstProfile, eInterlace_None,
                                 &dstRect, DP_SECURE_NONE, true);
    } else {
        blitStream->setDstConfig(mdpparam.dst_width, mdpparam.dst_height, dstFormat,
                                 eInterlace_None, &dstRect);
    }

    uint32_t dstSizes[3] = {
            static_cast<uint32_t>(mdpparam.dst_sizeList[0]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[1]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[2]),
    };

    if (hasValidBufferFd(dstHandle.get())) {
        blitStream->setDstBuffer(dstHandle->data[0], dstSizes,
                                 static_cast<uint32_t>(mdpparam.dst_planeNumber));
    } else {
        void* dstMva[3] = {
                reinterpret_cast<void*>(static_cast<uintptr_t>(
                        static_cast<uint32_t>(mdpparam.dst_MVAList[0]))),
                reinterpret_cast<void*>(static_cast<uintptr_t>(
                        static_cast<uint32_t>(mdpparam.dst_MVAList[1]))),
                reinterpret_cast<void*>(static_cast<uintptr_t>(
                        static_cast<uint32_t>(mdpparam.dst_MVAList[2]))),
        };
        blitStream->setDstBuffer(nullptr, dstMva, dstSizes,
                                 static_cast<uint32_t>(mdpparam.dst_planeNumber));
    }

    blitStream->setRotate(mdpparam.rotation);
    blitStream->setFlip(mdpparam.flip);

    if (mdpparam.pq_param.enable != 0) {
        populateLegacyPqParam(&dpPq, mdpparam.pq_param);
        blitStream->setPQParameter(dpPq);
    }

    if (!DpBlitStream::queryHWSupport(static_cast<uint32_t>(mdpparam.src_width),
                                      static_cast<uint32_t>(mdpparam.src_height),
                                      static_cast<uint32_t>(mdpparam.dst_width),
                                      static_cast<uint32_t>(mdpparam.dst_height),
                                      mdpparam.rotation, srcFormat, dstFormat, &dpPq, &srcRect)) {
        err = DP_STATUS_INVALID_PARAX;
    } else {
        err = blitStream->invalidate(nullptr);
    }

    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: Invalidate fail with error = %d\n", err);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::runAsyncBlitLocked(const HwMDPParamAUX& mdpparam,
                                             const DpPqConfig& pqconfig, bool mapHalFormat) {
    ::DpPqParam dpPq{};
    DP_COLOR_ENUM srcFormat = static_cast<DP_COLOR_ENUM>(mdpparam.src_format);
    DP_COLOR_ENUM dstFormat = static_cast<DP_COLOR_ENUM>(mdpparam.dst_format);
    if (mapHalFormat) {
        srcFormat = mapColorFormat(mdpparam.src_format);
        dstFormat = mapColorFormat(mdpparam.dst_format);
    }

    ALOGD("cobybit: Start\n");
    ScopedNativeHandle srcHandle(::android::makeFromAidl(mdpparam.inputHandle));
    ScopedNativeHandle dstHandle(::android::makeFromAidl(mdpparam.outputHandle));
    ScopedNativeHandle pqExtraHandles[2];

    if (!hasValidBufferFd(srcHandle.get()) || !hasValidBufferFd(dstHandle.get())) {
        ALOGE("BlitStreamFD: inputHandle:%p, outputHandle:%p\n", srcHandle.get(), dstHandle.get());
        return ::ndk::ScopedAStatus::fromStatus(DP_STATUS_UNKNOWN_ERROR);
    }

    uint32_t jobId = 0;
    int32_t dpFence = -1;
    DP_STATUS_ENUM err = mAsyncBlitStream->createJob(jobId, dpFence);
    if (err != DP_STATUS_RETURN_SUCCESS || dpFence < 0) {
        ALOGE("Mms: createJob fail with error = %d, dp_fence %d\n", err, dpFence);
        if (dpFence >= 0) {
            close(dpFence);
        }
        return ::ndk::ScopedAStatus::fromStatus(err != DP_STATUS_RETURN_SUCCESS
                                                        ? err
                                                        : DP_STATUS_UNKNOWN_ERROR);
    }

    mAsyncBlitStream->setConfigBegin(jobId);

    if (mdpparam.pq_param.enable != 0) {
        for (size_t i = 0; i < pqconfig.pqParam.size(); ++i) {
            const DpPqParamVideo& pqVideo = pqconfig.pqParam[i];
            if (pqVideo.enable == 0) {
                break;
            }
            std::memset(&dpPq, 0, sizeof(dpPq));
            dpPq.enable = static_cast<uint32_t>(pqVideo.enable);
            dpPq.scenario = static_cast<uint32_t>(pqconfig.scenario);
            dpPq.srcGamut = static_cast<uint32_t>(pqconfig.srcGamut);
            dpPq.dstGamut = static_cast<uint32_t>(pqconfig.dstGamut);
            dpPq.u.video.id = static_cast<uint32_t>(pqVideo.id);
            dpPq.u.video.timeStamp = static_cast<uint32_t>(pqVideo.timeStamp);
            dpPq.u.video.dispId = pqVideo.dispId;
            dpPq.u.video.isHDR2SDR = (pqVideo.isHDR2SDR != 0);
            dpPq.u.video.isThumbnail = (pqVideo.isThumbnail != 0);
            dpPq.u.video.videoScenario = static_cast<uint32_t>(pqVideo.videoScenario);
            dpPq.u.video.userScenario = static_cast<uint32_t>(pqVideo.userScenario);
            pqExtraHandles[i].reset(::android::makeFromAidl(pqVideo.grallocExtraHandle));
            dpPq.u.video.grallocExtraHandle = pqExtraHandles[i].get();
            dpPq.u.video.paramTable = static_cast<uint32_t>(pqVideo.paramTable);
            mAsyncBlitStream->setPQParameter(static_cast<uint32_t>(pqVideo.portId), dpPq);
        }
    }

    const auto srcProfile = static_cast<DP_PROFILE_ENUM>(mdpparam.src_profile);
    const auto dstProfile = static_cast<DP_PROFILE_ENUM>(mdpparam.dst_profile);
    const uint32_t userId = static_cast<uint32_t>(mdpparam.user_id);

    if (mdpparam.src_yPitch != 0) {
        const bool srcDoFlush = ((userId & 0xfff1u) == 0x0cf1u);
        mAsyncBlitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height,
                                       mdpparam.src_yPitch, mdpparam.src_uvPitch, srcFormat,
                                       srcProfile, eInterlace_None, DP_SECURE_NONE, srcDoFlush,
                                       static_cast<uint32_t>(mdpparam.src_compressed), nullptr, 0);
    } else {
        mAsyncBlitStream->setSrcConfig(mdpparam.src_width, mdpparam.src_height, srcFormat,
                                       eInterlace_None,
                                       static_cast<uint32_t>(mdpparam.src_compressed), 0);
    }

    const ::DpRect srcCrop(mdpparam.src_rect.x, mdpparam.src_rect.y, mdpparam.src_rect.w,
                           mdpparam.src_rect.h);
    mAsyncBlitStream->setSrcCrop(0, srcCrop);

    uint32_t srcSizes[3] = {
            static_cast<uint32_t>(mdpparam.src_sizeList[0]),
            static_cast<uint32_t>(mdpparam.src_sizeList[1]),
            static_cast<uint32_t>(mdpparam.src_sizeList[2]),
    };
    err = mAsyncBlitStream->setSrcBuffer(srcHandle->data[0], srcSizes,
                                         static_cast<uint32_t>(mdpparam.src_planeNumber), -1);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: setSrcBuffer fail with error = %d\n", err);
    }

    ::DpRect dstRoi(mdpparam.dst_rect.x, mdpparam.dst_rect.y, mdpparam.dst_rect.w,
                    mdpparam.dst_rect.h);
    if (mdpparam.dst_yPitch != 0) {
        const bool dstDoFlush = ((userId & 0xfff2u) == 0x0cf2u);
        mAsyncBlitStream->setDstConfig(0, mdpparam.dst_width, mdpparam.dst_height,
                                       mdpparam.dst_yPitch, mdpparam.dst_uvPitch, dstFormat,
                                       dstProfile, eInterlace_None, &dstRoi, DP_SECURE_NONE,
                                       dstDoFlush,
                                       static_cast<uint32_t>(mdpparam.dst_compressed), 0, nullptr);
    } else {
        mAsyncBlitStream->setDstConfig(0, mdpparam.dst_width, mdpparam.dst_height, dstFormat,
                                       eInterlace_None, &dstRoi,
                                       static_cast<uint32_t>(mdpparam.dst_compressed));
    }

    uint32_t dstSizes[3] = {
            static_cast<uint32_t>(mdpparam.dst_sizeList[0]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[1]),
            static_cast<uint32_t>(mdpparam.dst_sizeList[2]),
    };
    err = mAsyncBlitStream->setDstBuffer(0, dstHandle->data[0], dstSizes,
                                         static_cast<uint32_t>(mdpparam.dst_planeNumber), -1);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: setDstBuffer fail with error = %d\n", err);
    }

    if (mdpparam.transform != 0) {
        mAsyncBlitStream->setOrientation(0, static_cast<uint32_t>(mdpparam.transform));
    } else {
        mAsyncBlitStream->setRotate(0, mdpparam.rotation);
        mAsyncBlitStream->setFlip(0, mdpparam.flip);
    }

    mAsyncBlitStream->setConfigEnd();

    struct timeval tv{};
    tv.tv_sec = static_cast<time_t>(mdpparam.end_time.sec);
    tv.tv_usec = static_cast<suseconds_t>(mdpparam.end_time.usec);
    err = mAsyncBlitStream->invalidate(&tv);
    if (err != DP_STATUS_RETURN_SUCCESS) {
        ALOGE("Mms: Invalidate fail with error = %d\n", err);
        close(dpFence);
        delete mAsyncBlitStream;
        mAsyncBlitStream = new DpAsyncBlitStream();
        mAsyncBlitStream->setUser(DP_BLIT_GPU);
        return ::ndk::ScopedAStatus::fromStatus(err);
    }

    sync_wait(dpFence, -1);
    close(dpFence);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::BlitStreamAUX(const HwMDPParamAUX& mdpparam) {
    DpPqConfig emptyPqConfig{};
    pthread_mutex_lock(&mLock);
    ::ndk::ScopedAStatus status =
            runAsyncBlitLocked(mdpparam, emptyPqConfig, /*mapHalFormat=*/false);
    pthread_mutex_unlock(&mLock);
    return status;
}

::ndk::ScopedAStatus Mms::BlitStreamSF(const HwMDPParamAUX& mdpparam, const DpPqConfig& pqconfig) {
    pthread_mutex_lock(&mLock);
    ::ndk::ScopedAStatus status = runAsyncBlitLocked(mdpparam, pqconfig, /*mapHalFormat=*/true);
    pthread_mutex_unlock(&mLock);
    return status;
}

::ndk::ScopedAStatus Mms::get_mdp_stream_instance() {
    ALOGE("Mms: get_mdp_stream_instance Not Implement Yet!!!\n");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::query_multiport_support(int32_t /* param */) {
    ALOGE("Mms: query_multiport_support Not Implement Yet!!!\n");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::release_mdp_stream_instance(int32_t /* instance */) {
    ALOGE("Mms: release_mdp_stream_instance Not Implement Yet!!!\n");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Mms::mdp_stream_run(const HwMdpStreamParam& /* mdpparam */) {
    ALOGE("Mms: mdp_stream_run Not Implement Yet!!!\n");
    return ::ndk::ScopedAStatus::ok();
}

}  // namespace aidl::vendor::mediatek::hardware::mms
