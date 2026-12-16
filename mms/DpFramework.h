/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cutils/native_handle.h>
#include <sys/time.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

using buffer_handle_t = const native_handle_t*;

struct DpColorDesc;

enum DP_STATUS_ENUM {
    DP_STATUS_ABORTED_BY_USER = 4,
    DP_STATUS_ALL_TEST_DONE = 3,
    DP_STATUS_ALL_TPIPE_DONE = 2,
    DP_STATUS_BUFFER_DONE = 1,
    DP_STATUS_RETURN_SUCCESS = 0,
    DP_STATUS_INVALID_PARAX = -1,
    DP_STATUS_UNKNOWN_ERROR = -47,
};

enum DP_PROFILE_ENUM {
    DP_PROFILE_BT601 = 0,
    DP_PROFILE_BT709 = 1,
    DP_PROFILE_JPEG = 2,
    DP_PROFILE_FULL_BT601 = DP_PROFILE_JPEG,
    DP_PROFILE_BT2020 = 3,
    DP_PROFILE_FULL_BT709 = 4,
    DP_PROFILE_FULL_BT2020 = 5,
};

enum DP_MEDIA_TYPE_ENUM : uint32_t {
    MEDIA_UNKNOWN = 0,
    MEDIA_VIDEO = 1,
    MEDIA_PICTURE = 2,
    MEDIA_ISP_PREVIEW = 3,
    MEDIA_VIDEO_CODEC = 4,
    MEDIA_ISP_CAPTURE = 5,
};

enum DP_GAMUT_ENUM : uint32_t {
    DP_GAMUT_UNKNOWN = 0,
    DP_GAMUT_SRGB = 1,
    DP_GAMUT_DISPLAY_P3 = 2,
    DP_GAMUT_BT601 = 3,
    DP_GAMUT_BT709 = 4,
    DP_GAMUT_BT2020 = 5,
};

enum DpInterlaceFormat {
    eInterlace_None = 0,
    eTop_Field = 1,
    eBottom_Field = 2,
};

enum DpSecure {
    DP_SECURE_NONE = 0,
    DP_SECURE = 1,
    DP_SECURE_PROTECTED = 2,
    DP_SECURE_SHIFT = 8,
};

enum DpBlitUser : uint32_t {
    DP_BLIT_GENERAL_USER = 0,
    DP_BLIT_GPU = 1,
};

#define DP_COLORFMT_PACK(PACKED, LOOSE, VIDEO, PLANE, HFACTOR, VFACTOR, BITS, GROUP, SWAP_ENABLE, \
                         UNIQUEID)                                                                \
    (((PACKED) << 28) | ((LOOSE) << 27) | ((VIDEO) << 23) | ((PLANE) << 21) | ((HFACTOR) << 19) | \
     ((VFACTOR) << 18) | ((BITS) << 8) | ((GROUP) << 6) | ((SWAP_ENABLE) << 5) | ((UNIQUEID) << 0))

#define DP_COLOR_GET_BLOCK_MODE(color) ((0x00800000 & (color)) >> 23)
#define DP_COLOR_GET_PLANE_COUNT(color) ((0x00600000 & (color)) >> 21)
#define DP_COLOR_GET_H_SUBSAMPLE(color) ((0x00180000 & (color)) >> 19)
#define DP_COLOR_GET_V_SUBSAMPLE(color) ((0x00040000 & (color)) >> 18)
#define DP_COLOR_BITS_PER_PIXEL(color) ((0x0003FF00 & (color)) >> 8)
#define DP_COLOR_GET_COLOR_GROUP(color) ((0x000000C0 & (color)) >> 6)

enum DP_COLOR_ENUM {
    DP_COLOR_UNKNOWN = 0,
    DP_COLOR_GREY = DP_COLORFMT_PACK(0, 0, 0, 1, 0, 0, 8, 1, 0, 7),
    DP_COLOR_RGB565 = DP_COLORFMT_PACK(0, 0, 0, 1, 0, 0, 16, 0, 0, 0),
    DP_COLOR_RGB888 = DP_COLORFMT_PACK(0, 0, 0, 1, 0, 0, 24, 0, 1, 1),
    DP_COLOR_RGBA8888 = DP_COLORFMT_PACK(0, 0, 0, 1, 0, 0, 32, 0, 1, 2),
    DP_COLOR_BGRA8888 = DP_COLORFMT_PACK(0, 0, 0, 1, 0, 0, 32, 0, 0, 2),
    DP_COLOR_YUYV = DP_COLORFMT_PACK(0, 0, 0, 1, 1, 0, 16, 1, 0, 5),
    DP_COLOR_I420 = DP_COLORFMT_PACK(0, 0, 0, 3, 1, 1, 8, 1, 0, 8),
    DP_COLOR_YV12 = DP_COLORFMT_PACK(0, 0, 0, 3, 1, 1, 8, 1, 1, 8),
    DP_COLOR_NV12 = DP_COLORFMT_PACK(0, 0, 0, 2, 1, 1, 8, 1, 0, 12),
    DP_COLOR_NV21 = DP_COLORFMT_PACK(0, 0, 0, 2, 1, 1, 8, 1, 1, 12),
    DP_COLOR_NV16 = DP_COLORFMT_PACK(0, 0, 0, 2, 1, 0, 8, 1, 0, 13),
    DP_COLOR_420_BLKP_UFO = DP_COLORFMT_PACK(0, 0, 5, 2, 1, 1, 256, 1, 0, 12),
    DP_COLOR_420_BLKP_UFO_AUO = DP_COLORFMT_PACK(0, 0, 13, 2, 1, 1, 256, 1, 0, 12),
    DP_COLOR_420_BLKP = DP_COLORFMT_PACK(0, 0, 1, 2, 1, 1, 256, 1, 0, 12),
    DP_COLOR_420_BLKI = DP_COLORFMT_PACK(0, 0, 3, 2, 1, 1, 256, 1, 0, 12),
    DP_COLOR_RGBA1010102 = DP_COLORFMT_PACK(1, 0, 0, 1, 0, 0, 32, 0, 1, 2),
    DP_COLOR_420_BLKP_10_H = DP_COLORFMT_PACK(1, 0, 1, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_10_V = DP_COLORFMT_PACK(1, 1, 1, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_10_H_JUMP = DP_COLORFMT_PACK(1, 0, 9, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_10_V_JUMP = DP_COLORFMT_PACK(1, 1, 9, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_UFO_10_H = DP_COLORFMT_PACK(1, 0, 5, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_UFO_10_V = DP_COLORFMT_PACK(1, 1, 5, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_UFO_10_H_JUMP = DP_COLORFMT_PACK(1, 0, 13, 2, 1, 1, 320, 1, 0, 12),
    DP_COLOR_420_BLKP_UFO_10_V_JUMP = DP_COLORFMT_PACK(1, 1, 13, 2, 1, 1, 320, 1, 0, 12),
};

class DpRect {
  public:
    DpRect() : x(0), sub_x(0), y(0), sub_y(0), w(0), sub_w(0), h(0), sub_h(0) {}

    DpRect(int32_t in_x, int32_t in_y, int32_t in_w, int32_t in_h, uint32_t in_sub_x = 0,
           uint32_t in_sub_y = 0, uint32_t in_sub_w = 0, uint32_t in_sub_h = 0)
        : x(in_x),
          sub_x(in_sub_x),
          y(in_y),
          sub_y(in_sub_y),
          w(in_w),
          sub_w(in_sub_w),
          h(in_h),
          sub_h(in_sub_h) {}

    DpRect(const DpRect& rt)
        : x(rt.x),
          sub_x(rt.sub_x),
          y(rt.y),
          sub_y(rt.sub_y),
          w(rt.w),
          sub_w(rt.sub_w),
          h(rt.h),
          sub_h(rt.sub_h) {}

    ~DpRect() {}

    DpRect& operator=(const DpRect& rval) {
        if (this != &rval) {
            x = rval.x;
            sub_x = rval.sub_x;
            y = rval.y;
            sub_y = rval.sub_y;
            w = rval.w;
            sub_w = rval.sub_w;
            h = rval.h;
            sub_h = rval.sub_h;
        }
        return *this;
    }

    int32_t x;
    uint32_t sub_x;
    int32_t y;
    uint32_t sub_y;
    int32_t w;
    uint32_t sub_w;
    int32_t h;
    uint32_t sub_h;
};

static_assert(sizeof(DpRect) == 0x20, "DpRect must be 32 bytes");

// Layout verified against gold's Android 15 libdpframework.so (0xa60 = 2656 bytes on arm64).
struct DpVideoParamLayout {
    uint32_t id;                      // +0x00 (DpPqParam +0x10)
    uint32_t timeStamp;               // +0x04 (DpPqParam +0x14)
    int32_t dispId;                   // +0x08 (DpPqParam +0x18)
    bool isHDR2SDR;                   // +0x0c (DpPqParam +0x1c)
    bool isThumbnail;                 // +0x0d (DpPqParam +0x1d)
    uint16_t pad0;                    // +0x0e
    uint32_t videoScenario;           // +0x10 (DpPqParam +0x20)
    uint32_t userScenario;            // +0x14 (DpPqParam +0x24)
    uint8_t reserved0[0x30];          // +0x18..0x47
    buffer_handle_t grallocExtraHandle;  // +0x48 (DpPqParam +0x58 on LP64)
    uint8_t reserved1[0x350 - 0x48 - sizeof(buffer_handle_t)];
    uint32_t paramTable;              // +0x350 (DpPqParam +0x360 on LP64)
};

struct DpImageParamLayout {
    bool withHist;
    uint8_t pad[3];
    uint32_t info[20];
    uint32_t iso;  // +0x54 (DpPqParam +0x64)
};

union DpPqParamUnion {
    DpVideoParamLayout video;
    DpImageParamLayout image;
    uint8_t raw[0xa50];
};

struct DpPqParam {
    uint32_t enable;         // +0x00
    uint32_t scenario;       // +0x04
    uint32_t srcGamut;       // +0x08
    uint32_t dstGamut;       // +0x0c
    DpPqParamUnion u;        // +0x10..0xa5f
};

#if defined(__LP64__)
static_assert(sizeof(DpPqParam) == 0xa60, "DpPqParam must match libdpframework.so (0xa60)");
static_assert(offsetof(DpPqParam, u.video.id) == 0x10);
static_assert(offsetof(DpPqParam, u.video.timeStamp) == 0x14);
static_assert(offsetof(DpPqParam, u.video.dispId) == 0x18);
static_assert(offsetof(DpPqParam, u.video.isHDR2SDR) == 0x1c);
static_assert(offsetof(DpPqParam, u.video.isThumbnail) == 0x1d);
static_assert(offsetof(DpPqParam, u.video.videoScenario) == 0x20);
static_assert(offsetof(DpPqParam, u.video.userScenario) == 0x24);
static_assert(offsetof(DpPqParam, u.video.grallocExtraHandle) == 0x58);
static_assert(offsetof(DpPqParam, u.video.paramTable) == 0x360);
static_assert(offsetof(DpPqParam, u.image.iso) == 0x64);
#endif

// Size (0xb70) and inline field offsets (0xb4, 0xb8, 0xb9) verified against stock mms-service
// and libdpframework.so on gold.
class DpBlitStream {
  public:
    static bool queryHWSupport(uint32_t srcWidth, uint32_t srcHeight, uint32_t dstWidth,
                               uint32_t dstHeight, int32_t orientation = 0,
                               DP_COLOR_ENUM srcFormat = DP_COLOR_UNKNOWN,
                               DP_COLOR_ENUM dstFormat = DP_COLOR_UNKNOWN,
                               DpPqParam* pqParam = nullptr, DpRect* srcCrop = nullptr);

    DpBlitStream();
    ~DpBlitStream();

    DP_STATUS_ENUM setSrcBuffer(void** pVAddrList, void** pMVAddrList, uint32_t* pSizeList,
                                uint32_t planeNumber);
    DP_STATUS_ENUM setSrcBuffer(int32_t fileDesc, uint32_t* sizeList, uint32_t planeNumber);

    DP_STATUS_ENUM setSrcConfig(int32_t width, int32_t height, DP_COLOR_ENUM format,
                                DpInterlaceFormat field = eInterlace_None, DpRect* pROI = nullptr);
    DP_STATUS_ENUM setSrcConfig(int32_t width, int32_t height, int32_t yPitch, int32_t uvPitch,
                                DP_COLOR_ENUM format, DP_PROFILE_ENUM profile = DP_PROFILE_BT601,
                                DpInterlaceFormat field = eInterlace_None, DpRect* pROI = nullptr,
                                DpSecure secure = DP_SECURE_NONE, bool doFlush = true);

    DP_STATUS_ENUM setDstBuffer(void** pVABaseList, void** pMVABaseList, uint32_t* pSizeList,
                                uint32_t planeNumber);
    DP_STATUS_ENUM setDstBuffer(int32_t fileDesc, uint32_t* pSizeList, uint32_t planeNumber);

    DP_STATUS_ENUM setDstConfig(int32_t width, int32_t height, DP_COLOR_ENUM format,
                                DpInterlaceFormat field = eInterlace_None, DpRect* pROI = nullptr);
    DP_STATUS_ENUM setDstConfig(int32_t width, int32_t height, int32_t yPitch, int32_t uvPitch,
                                DP_COLOR_ENUM format, DP_PROFILE_ENUM profile = DP_PROFILE_BT601,
                                DpInterlaceFormat field = eInterlace_None, DpRect* pROI = nullptr,
                                DpSecure secure = DP_SECURE_NONE, bool doFlush = true);

    // Inline in MediaTek's DpBlitStream.h (not exported out-of-line by libdpframework.so).
    DP_STATUS_ENUM setRotate(int32_t rotation) {
        if (m_rotation != rotation) {
            m_rotation = rotation;
            m_frameChange = true;
        }
        return DP_STATUS_RETURN_SUCCESS;
    }

    DP_STATUS_ENUM setFlip(int flip) {
        const bool flipBool = (flip != 0);
        if (m_flipStatus != flipBool) {
            m_flipStatus = flipBool;
            m_frameChange = true;
        }
        return DP_STATUS_RETURN_SUCCESS;
    }

    DP_STATUS_ENUM setPQParameter(const DpPqParam& pParam);
    DP_STATUS_ENUM invalidate(struct timeval* endTime = nullptr);

  private:
    uint8_t m_PrePadding[0xb4];
    int32_t m_rotation;
    bool m_frameChange;
    bool m_flipStatus;
    uint8_t m_PostPadding[0xb70 - 0xba];
};

#if defined(__LP64__)
static_assert(sizeof(DpBlitStream) == 0xb70, "DpBlitStream size must match libdpframework.so");
#endif

// Size (0xad80) and Android 15 method signatures verified against libdpframework.so on gold.
class DpAsyncBlitStream {
  public:
    DpAsyncBlitStream();
    ~DpAsyncBlitStream();

    DP_STATUS_ENUM createJob(uint32_t& jobID, int32_t& fence);
    DP_STATUS_ENUM setConfigBegin(uint32_t jobID);

    DP_STATUS_ENUM setSrcBuffer(int32_t fileDesc, uint32_t* sizeList, uint32_t planeNumber,
                                int32_t fenceFd = -1);

    DP_STATUS_ENUM setSrcConfig(int32_t width, int32_t height, DP_COLOR_ENUM format,
                                DpInterlaceFormat field, uint32_t compressed, uint32_t flag = 0);
    DP_STATUS_ENUM setSrcConfig(int32_t width, int32_t height, int32_t yPitch, int32_t uvPitch,
                                DP_COLOR_ENUM format, DP_PROFILE_ENUM profile,
                                DpInterlaceFormat field, DpSecure secure, bool doFlush,
                                uint32_t compressed, DpColorDesc* colorDesc = nullptr,
                                uint32_t flag = 0);

    DP_STATUS_ENUM setSrcCrop(uint32_t portIndex, DpRect roi);

    DP_STATUS_ENUM setDstBuffer(uint32_t portIndex, int32_t fileDesc, uint32_t* pSizeList,
                                uint32_t planeNumber, int32_t fenceFd = -1);

    DP_STATUS_ENUM setDstConfig(uint32_t portIndex, int32_t width, int32_t height,
                                DP_COLOR_ENUM format, DpInterlaceFormat field, DpRect* pROI,
                                uint32_t compressed);
    DP_STATUS_ENUM setDstConfig(uint32_t portIndex, int32_t width, int32_t height, int32_t yPitch,
                                int32_t uvPitch, DP_COLOR_ENUM format, DP_PROFILE_ENUM profile,
                                DpInterlaceFormat field, DpRect* pROI, DpSecure secure,
                                bool doFlush, uint32_t compressed, int32_t flag = 0,
                                DpColorDesc* colorDesc = nullptr);

    DP_STATUS_ENUM setConfigEnd();
    DP_STATUS_ENUM setRotate(uint32_t portIndex, int32_t rotation);
    DP_STATUS_ENUM setFlip(uint32_t portIndex, int flip);
    DP_STATUS_ENUM setOrientation(uint32_t portIndex, uint32_t transform);
    DP_STATUS_ENUM setPQParameter(uint32_t portIndex, const DpPqParam& pqParam);
    DP_STATUS_ENUM setUser(uint32_t eID = 0);
    DP_STATUS_ENUM invalidate(struct timeval* endTime = nullptr);

  private:
    uint8_t m_Opaque[0xad80];
};

#if defined(__LP64__)
static_assert(sizeof(DpAsyncBlitStream) == 0xad80,
              "DpAsyncBlitStream size must match libdpframework.so");
#endif
