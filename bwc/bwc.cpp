/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "BWC"

#include "bwc.h"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/ioctl.h>
#include <log/log.h>
#include <mutex>
#include <unistd.h>

namespace {

constexpr const char* kSmiDevPath = "/dev/MTK_SMI";
constexpr const char* kEmiCtrlPath = "/sys/bus/platform/drivers/mem_bw_ctrl/concurrency_scenario";
constexpr const char* kMmqosScenPrimaryPath =
        "/sys/devices/platform/soc/soc:interconnect/mmqos_hrt/mtk_mmqos_scen";
constexpr const char* kMmqosScenFallbackPath =
        "/sys/devices/platform/interconnect/mmqos_hrt/mtk_mmqos_scen";
constexpr const char* kCamMaxBwPrimaryPath =
        "/sys/devices/platform/soc/soc:interconnect/mmqos_hrt/camera_max_bw";
constexpr const char* kCamMaxBwFallbackPath =
        "/sys/devices/platform/interconnect/mmqos_hrt/camera_max_bw";

struct MTK_SMI_BWC_CONFIG {
    int scenario;
    int b_on_off;
};

struct MTK_SMI_BWC_INFO_SET {
    int property;
    int value1;
    int value2;
};

struct MTK_MMDVFS_CMD {
    unsigned int type;
    int scen;
    unsigned int sensor_size;
    unsigned int sensor_fps;
    unsigned int camera_mode;
    unsigned int boost_disable;
    unsigned int ddr_type;
    unsigned int step;
    unsigned int mmclk_ir;
    unsigned int venc_size;
    unsigned int ret;
};

struct MTK_MMDVFS_QOS_CMD {
    unsigned int type;
    unsigned int max_cam_bw;
    unsigned int ret;
};

static_assert(sizeof(MTK_SMI_BWC_CONFIG) == 0x08, "MTK_SMI_BWC_CONFIG ABI mismatch");
static_assert(sizeof(MTK_SMI_BWC_INFO_SET) == 0x0c, "MTK_SMI_BWC_INFO_SET ABI mismatch");
static_assert(sizeof(MTK_SMI_BWC_MM_INFO_USER) == 0x38, "MTK_SMI_BWC_MM_INFO_USER ABI mismatch");
static_assert(sizeof(MTK_MMDVFS_CMD) == 0x2c, "MTK_MMDVFS_CMD ABI mismatch");
static_assert(sizeof(MTK_MMDVFS_QOS_CMD) == 0x0c, "MTK_MMDVFS_QOS_CMD ABI mismatch");

#define MTK_IOC_SMI_BWC_CONFIG _IOW('O', 24, MTK_SMI_BWC_CONFIG)
#define MTK_IOC_SMI_BWC_INFO_SET _IOWR('O', 28, MTK_SMI_BWC_INFO_SET)
#define MTK_IOC_SMI_BWC_INFO_GET _IOWR('O', 29, MTK_SMI_BWC_MM_INFO_USER)
#define MTK_IOC_MMDVFS_CMD _IOW('O', 88, MTK_MMDVFS_CMD)
#define MTK_IOC_MMDVFS_QOS_CMD _IOW('O', 89, MTK_MMDVFS_QOS_CMD)

struct MmdvfsCamWorkLoad {
    int cam_id;
    uint32_t sen_fps;
    uint32_t sen_size;
    uint32_t pd;
    uint32_t video;
    double vb_ratio;
    double vb_time;
    bool rawi;
    bool yuv;
    double raw_bbp;
    bool is_smvr;
};

static_assert(sizeof(MmdvfsCamWorkLoad) == 0x40, "MmdvfsCamWorkLoad ABI mismatch");

std::mutex gMmdvfsLock;
int gSmiMmdvfsFd = -1;
int gMmqosScenFd = -1;
int gSmiQosFd = -1;
int gCamMaxBwFd = -1;
MmdvfsCamWorkLoad* gCamSlots[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};

int openSysfsWithFallback(const char* primary, const char* fallback) {
    int fd = open(primary, O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        return fd;
    }
    int saved_errno = errno;
    ALOGE("open %s failed: %s", primary, strerror(saved_errno));
    fd = open(fallback, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("open %s failed: %s", fallback, strerror(errno));
    }
    return fd;
}

int runMmdvfsCmdLocked(MTK_MMDVFS_CMD* cmd) {
    if (gSmiMmdvfsFd == -1) {
        gSmiMmdvfsFd = open(kSmiDevPath, O_RDONLY | O_CLOEXEC);
    }
    if (gSmiMmdvfsFd < 0 || ioctl(gSmiMmdvfsFd, MTK_IOC_MMDVFS_CMD, cmd) < 0) {
        ALOGE("MTK_IOC_MMDVFS_CMD failed: %s", strerror(errno));
        if (gSmiMmdvfsFd >= 0) {
            close(gSmiMmdvfsFd);
        }
        gSmiMmdvfsFd = -1;
        return -1;
    }
    return 0;
}

}  // namespace

BWCProfile profileSetting[1] = {
        BWCProfile(0, "BWCPT_NONE", 0, "CON_SCE_NORMAL"),
};

BWCProfile defaultProfileSetting[18] = {
        BWCProfile(0, "BWCPT_NONE", 0, "CON_SCE_NORMAL"),
        BWCProfile(1, "BWCPT_VIDEO_NORMAL", 12, "CON_SCE_NORMAL"),
        BWCProfile(2, "BWCPT_CAMERA_PREVIEW", 12, "CON_SCE_NORMAL"),
        BWCProfile(3, "BWCPT_CAMERA_ZSD", 12, "CON_SCE_NORMAL"),
        BWCProfile(4, "BWCPT_CAMERA_CAPTURE", 12, "CON_SCE_NORMAL"),
        BWCProfile(5, "BWCPT_CAMERA_ICFP", 12, "CON_SCE_NORMAL"),
        BWCProfile(6, "BWCPT_VIDEO_SWDEC_PLAYBACK", 9, "CON_SCE_NORMAL"),
        BWCProfile(7, "BWCPT_VIDEO_PLAYBACK", 9, "CON_SCE_NORMAL"),
        BWCProfile(8, "BWCPT_VIDEO_PLAYBACK_HIGH_FPS", 9, "CON_SCE_NORMAL"),
        BWCProfile(7, "BWCPT_VIDEO_PLAYBACK", 9, "CON_SCE_NORMAL"),
        BWCProfile(10, "BWCPT_VIDEO_TELEPHONY", 12, "CON_SCE_NORMAL"),
        BWCProfile(11, "BWCPT_VIDEO_RECORD", 12, "CON_SCE_NORMAL"),
        BWCProfile(12, "BWCPT_VIDEO_RECORD_CAMERA", 12, "CON_SCE_NORMAL"),
        BWCProfile(13, "BWCPT_VIDEO_RECORD_SLOWMOTION", 12, "CON_SCE_NORMAL"),
        BWCProfile(14, "BWCPT_VIDEO_SNAPSHOT", 12, "CON_SCE_NORMAL"),
        BWCProfile(15, "BWCPT_VIDEO_LIVE_PHOTO", 0, "CON_SCE_NORMAL"),
        BWCProfile(16, "BWCPT_VIDEO_WIFI_DISPLAY", 0, "CON_SCE_NORMAL"),
        BWCProfile(17, "BWCPT_FORCE_MMDVFS", 0, nullptr),
};

BWCProfileAdapter defaultProfileAdaptor(profileSetting, 1);
BWCProfileAdapter profileAdaptor(defaultProfileSetting, 18);
BWCProfileHelper profileHelper(&profileAdaptor, &defaultProfileAdaptor);

void BWC_SIZE::LoadFromProperty(const char*) {
    ALOGW("BWC_SIZE::LoadFromProperty is not supported on this platform");
}

void BWC_SIZE::SetToProperty(const char*) const {
    ALOGW("BWC_SIZE::SetToProperty is not supported on this platform");
}

void BWC_INT::LoadFromProperty(const char*) {
    ALOGW("BWC_INT::LoadFromProperty is not supported on this platform");
}

void BWC_INT::SetToProperty(const char*) const {
    ALOGW("BWC_INT::SetToProperty is not supported on this platform");
}

unsigned long BWC_SETTING::CalcThroughput_VR() const {
    const unsigned long sensor = static_cast<unsigned long>(sensor_size.w * sensor_size.h);
    const unsigned long vr = static_cast<unsigned long>(vr_size.w * vr_size.h);
    const unsigned long disp = static_cast<unsigned long>(disp_size.w * disp_size.h);
    const unsigned long tv = static_cast<unsigned long>(tv_size.w * tv_size.h);
    const unsigned long pixels = ((sensor + vr + disp) * 2UL + tv) * static_cast<unsigned long>(fps);
    return static_cast<unsigned long>(static_cast<float>(pixels) * 1.5f);
}

unsigned long BWC_SETTING::CalcThroughput_VT() const {
    const unsigned long vr = static_cast<unsigned long>(vr_size.w * vr_size.h);
    const unsigned long sensor = static_cast<unsigned long>(sensor_size.w * sensor_size.h);
    const unsigned long disp = static_cast<unsigned long>(disp_size.w * disp_size.h);
    const unsigned long tv = static_cast<unsigned long>(tv_size.w * tv_size.h);
    const unsigned long pixels = (vr + (vr + sensor + disp + tv) * 2UL) *
                                 static_cast<unsigned long>(fps);
    return static_cast<unsigned long>(static_cast<float>(pixels) * 1.5f);
}

void BWC_SETTING::DumpInfo() {
    ALOGI("BWC_SETTING::DumpInfo-------\n\n");
    ALOGI("%20s = %6ld x %6ld\n", "sensor_size", sensor_size.w, sensor_size.h);
    ALOGI("%20s = %6ld x %6ld\n", "vr_size", vr_size.w, vr_size.h);
    ALOGI("%20s = %6ld x %6ld\n", "disp_size", disp_size.w, disp_size.h);
    ALOGI("%20s = %6ld x %6ld\n", "tv_size", tv_size.w, tv_size.h);
    ALOGI("%20s = %6ld\n", "fps", static_cast<long>(fps));
    ALOGI("%20s = %6ld\n", "venc_codec_type", static_cast<long>(venc_codec_type));
    ALOGI("%20s = %6ld\n", "vdec_codec_type", static_cast<long>(vdec_codec_type));
    ALOGI("----------------------------\n\n");
}

int BWC::Profile_Change(BWC_PROFILE_TYPE, bool) {
    return 0;
}

int BWC::SensorSize_Set(const BWC_SIZE& sensor_size) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(1, static_cast<int>(sensor_size.w),
                                      static_cast<int>(sensor_size.h));
}

BWC_SIZE BWC::SensorSize_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return {info.sensor_size[0], info.sensor_size[1]};
    }
    return {0, 0};
}

int BWC::VideoRecordSize_Set(const BWC_SIZE& vr_size) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(2, static_cast<int>(vr_size.w), static_cast<int>(vr_size.h));
}

BWC_SIZE BWC::VideoRecordSize_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return {info.video_record_size[0], info.video_record_size[1]};
    }
    return {0, 0};
}

int BWC::DisplaySize_Set(const BWC_SIZE& disp_size) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(3, static_cast<int>(disp_size.w),
                                      static_cast<int>(disp_size.h));
}

BWC_SIZE BWC::DisplaySize_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return {info.display_size[0], info.display_size[1]};
    }
    return {0, 0};
}

int BWC::TvOutSize_Set(const BWC_SIZE& tv_size) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(4, static_cast<int>(tv_size.w), static_cast<int>(tv_size.h));
}

BWC_SIZE BWC::TvOutSize_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return {info.tv_out_size[0], info.tv_out_size[1]};
    }
    return {0, 0};
}

int BWC::Fps_Set(int fps) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(5, fps, 0);
}

int BWC::Fps_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return info.fps;
    }
    return 0;
}

int BWC::VideoEncodeCodec_Set(BWC_VCODEC_TYPE codec_type) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(6, static_cast<int>(codec_type), 0);
}

BWC_VCODEC_TYPE BWC::VideoEncodeCodec_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return static_cast<BWC_VCODEC_TYPE>(info.video_encode_codec);
    }
    return BWCVT_NONE;
}

int BWC::VideoDecodeCodec_Set(BWC_VCODEC_TYPE codec_type) {
    BWCHelper helper;
    return helper.set_bwc_mm_property(7, static_cast<int>(codec_type), 0);
}

BWC_VCODEC_TYPE BWC::VideoDecodeCodec_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        return static_cast<BWC_VCODEC_TYPE>(info.video_decode_codec);
    }
    return BWCVT_NONE;
}

void BWC::_Profile_Set(BWC_PROFILE_TYPE) {
    ALOGW("BWC::_Profile_Set is not supported on this platform, use Profile_Change instead");
}

void BWC::_Profile_Add(BWC_PROFILE_TYPE profile_type) {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        helper.profile_add(&info, profile_type);
        ALOGI("BWC::_Profile_Add should not be used outside BWC lib");
    }
}

void BWC::_Profile_Remove(BWC_PROFILE_TYPE profile_type) {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) == 0) {
        helper.profile_remove(&info, profile_type);
        ALOGI("BWC::_Profile_Remove should not be used outside BWC lib");
    }
}

int BWC::_Profile_Get() {
    BWCHelper helper;
    MTK_SMI_BWC_MM_INFO_USER info{};
    if (helper.get_bwc_mm_property(&info) != 0) {
        return -1;
    }
    ALOGI("BWC::_Profile_Get should not be used outside BWC lib");
    return helper.profile_get(&info);
}

int BWC::property_name_str_get(const char*, char*) {
    ALOGW("BWC::property_name_str_get is not supported on this platform");
    return 0;
}

int BWC::smi_bw_ctrl_set(BWC_PROFILE_TYPE profile_type, BWC_VCODEC_TYPE, bool b_on) {
    int fd = open(kSmiDevPath, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("Open SMI(%s) driver file failed: %s", kSmiDevPath, strerror(errno));
        return -1;
    }
    int smi_profile = profileHelper.getSMIProfile(static_cast<int>(profile_type));
    if (smi_profile == -1) {
        ALOGE("Given profile type:%d cannot find bwc mapping profile",
              static_cast<int>(profile_type));
        close(fd);
        return -1;
    }
    MTK_SMI_BWC_CONFIG cfg{smi_profile, b_on ? 1 : 0};
    if (ioctl(fd, MTK_IOC_SMI_BWC_CONFIG, &cfg) < 0) {
        ALOGE("MTK_IOC_SMI_BWC_CONFIG failed: %s", strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int BWC::emi_bw_ctrl_set(BWC_PROFILE_TYPE profile_type, BWC_VCODEC_TYPE, bool b_on,
                         char* out_str) {
    if (out_str == nullptr) {
        ALOGE("String handler is unavailable");
        return -1;
    }
    const char* emi_str = profileHelper.getEmiProfileStr(static_cast<int>(profile_type));
    if (emi_str == nullptr) {
        ALOGE("Invalid profile_type = %d", static_cast<int>(profile_type));
        return -1;
    }
    snprintf(out_str, 32, "%s%s", emi_str, b_on ? " ON" : " OFF");
    int fd = open(kEmiCtrlPath, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("fail to open mem_bw_ctrl driver file");
        return -1;
    }
    ssize_t written = write(fd, out_str, strlen(out_str));
    if (written < 0) {
        ALOGE("fail to write mem_bw_ctrl driver file");
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

void BWC::emi_ddr_type_string_get(char*, int) {}

int BWC::emi_ddr_type_get() {
    return -1;
}

int BWC::modem_speed_profile_set(MODEM_SPEED_PROFILE) {
    return 0;
}

BWC_MONITOR::BWC_MONITOR() : mSmiFd(-1) {
    (void)mSmiFd;
}

BWC_MONITOR::~BWC_MONITOR() = default;

int BWC_MONITOR::start() {
    return 0;
}

int BWC_MONITOR::stop() {
    return 0;
}

unsigned int BWC_MONITOR::get_smi_bw_state() {
    return 0x007e9000U;
}

unsigned int BWC_MONITOR::query_hwc_max_pixel() {
    unsigned int state = get_smi_bw_state();
    return state != 0 ? state : 0x00dd7c00U;
}

const char* BwcProfileType_GetStr(BWC_PROFILE_TYPE profile) {
    const char* name = profileHelper.getName(static_cast<int>(profile));
    if (name == nullptr) {
        ALOGE("Invalid profile_type = %d", static_cast<int>(profile));
        return "UNKNOWN";
    }
    return name;
}

int BWCHelper::set_bwc_mm_property(int prop_id, int value1, int value2) {
    int fd = open(kSmiDevPath, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("Open SMI(%s) driver file failed: %s", kSmiDevPath, strerror(errno));
        return -1;
    }
    MTK_SMI_BWC_INFO_SET req{prop_id, value1, value2};
    if (ioctl(fd, MTK_IOC_SMI_BWC_INFO_SET, &req) < 0) {
        ALOGE("MTK_IOC_SMI_BWC_INFO_SET failed: %s", strerror(errno));
        close(fd);
        return -1;
    }
    if (close(fd) == -1) {
        ALOGE("Close SMI(%s) driver file failed: %s", kSmiDevPath, strerror(errno));
        return -1;
    }
    return 0;
}

int BWCHelper::get_bwc_mm_property(MTK_SMI_BWC_MM_INFO_USER* properties) {
    int fd = open(kSmiDevPath, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("Open SMI(%s) driver file failed: %s", kSmiDevPath, strerror(errno));
        return -1;
    }
    if (ioctl(fd, MTK_IOC_SMI_BWC_INFO_GET, properties) < 0) {
        ALOGE("MTK_IOC_SMI_BWC_INFO_GET failed: %s", strerror(errno));
        close(fd);
        return -1;
    }
    if (close(fd) == -1) {
        ALOGE("Close SMI(%s) driver file failed: %s", kSmiDevPath, strerror(errno));
        return -1;
    }
    return 0;
}

int BWCHelper::profile_add(MTK_SMI_BWC_MM_INFO_USER* properties, BWC_PROFILE_TYPE profile) {
    properties->concurrent_profile |= (1 << static_cast<int>(profile));
    return set_bwc_mm_property(0, properties->concurrent_profile, 0);
}

int BWCHelper::profile_remove(MTK_SMI_BWC_MM_INFO_USER* properties, BWC_PROFILE_TYPE profile) {
    properties->concurrent_profile &= ~(1 << static_cast<int>(profile));
    return set_bwc_mm_property(0, properties->concurrent_profile, 0);
}

int BWCHelper::profile_get(MTK_SMI_BWC_MM_INFO_USER* properties) {
    return properties->concurrent_profile;
}

BWCProfile::BWCProfile(int bwc_profile, const char* name, int smi_profile,
                       const char* emi_profile_str)
    : mBwcProfile(bwc_profile),
      mSmiProfile(smi_profile),
      mEmiProfileStr(emi_profile_str),
      mName(name) {}

int BWCProfile::getBwcProfile() {
    return mBwcProfile;
}

int BWCProfile::getSMIProfile() {
    return mSmiProfile;
}

const char* BWCProfile::getEmiProfileStr() {
    return mEmiProfileStr;
}

const char* BWCProfile::getName() {
    return mName;
}

BWCProfileAdapter::BWCProfileAdapter(BWCProfile* profiles, int total)
    : mProfiles(profiles), mTotal(total), mExtendProfiles(nullptr), mExtendTotal(0) {
    (void)mExtendProfiles;
    (void)mExtendTotal;
}

BWCProfile* BWCProfileAdapter::getProfile(int bwc_profile) {
    if (mProfiles == nullptr || mTotal < 1) {
        return nullptr;
    }
    for (int i = 0; i < mTotal; ++i) {
        if (mProfiles[i].getBwcProfile() == bwc_profile) {
            return &mProfiles[i];
        }
    }
    return nullptr;
}

int BWCProfileAdapter::getSMIProfile(int bwc_profile) {
    BWCProfile* p = getProfile(bwc_profile);
    return p != nullptr ? p->getSMIProfile() : -1;
}

const char* BWCProfileAdapter::getEmiProfileStr(int bwc_profile) {
    BWCProfile* p = getProfile(bwc_profile);
    return p != nullptr ? p->getEmiProfileStr() : nullptr;
}

const char* BWCProfileAdapter::getName(int bwc_profile) {
    BWCProfile* p = getProfile(bwc_profile);
    return p != nullptr ? p->getName() : nullptr;
}

void BWCProfileAdapter::dump() {
    if (mProfiles == nullptr) {
        return;
    }
    for (int i = 0; i < mTotal; ++i) {
        ALOGI("%s:%d,%s", mProfiles[i].getName() ? mProfiles[i].getName() : "NULL",
              mProfiles[i].getSMIProfile(),
              mProfiles[i].getEmiProfileStr() ? mProfiles[i].getEmiProfileStr() : "NONE");
    }
}

BWCProfileHelper::BWCProfileHelper(BWCProfileAdapter* normal, BWCProfileAdapter* default_adapter)
    : mNormalAdapter(normal), mDefaultAdapter(default_adapter) {}

int BWCProfileHelper::getSMIProfile(int bwc_profile) {
    int smi = -1;
    if (mNormalAdapter != nullptr) {
        smi = mNormalAdapter->getSMIProfile(bwc_profile);
    }
    if (smi < 0 && mDefaultAdapter != nullptr) {
        smi = mDefaultAdapter->getSMIProfile(bwc_profile);
    }
    return smi;
}

const char* BWCProfileHelper::getEmiProfileStr(int bwc_profile) {
    const char* str = nullptr;
    if (mNormalAdapter != nullptr) {
        str = mNormalAdapter->getEmiProfileStr(bwc_profile);
    }
    if (str == nullptr && mDefaultAdapter != nullptr) {
        str = mDefaultAdapter->getEmiProfileStr(bwc_profile);
    }
    return str;
}

const char* BWCProfileHelper::getName(int bwc_profile) {
    const char* str = nullptr;
    if (mNormalAdapter != nullptr) {
        str = mNormalAdapter->getName(bwc_profile);
    }
    if (str == nullptr && mDefaultAdapter != nullptr) {
        str = mDefaultAdapter->getName(bwc_profile);
    }
    return str;
}

extern "C" int mmdvfs_set(int, ...) {
    return 0;
}

extern "C" int mmdvfs_query(int scenario, ...) {
    MTK_MMDVFS_CMD cmd{};
    unsigned int camera_mode = 1;

    va_list args;
    va_start(args, scenario);
    for (;;) {
        int key = va_arg(args, int);
        if (key == 12) {
            break;
        }
        int val = va_arg(args, int);
        switch (key) {
            case 0:
                cmd.sensor_size = static_cast<unsigned int>(val);
                break;
            case 1:
                cmd.sensor_fps = static_cast<unsigned int>(val);
                break;
            case 2:
                camera_mode = val ? (camera_mode | 0x2U) : (camera_mode & ~0x2U);
                break;
            case 3:
                camera_mode = val ? (camera_mode | 0x4U) : (camera_mode & ~0x4U);
                break;
            case 4:
                camera_mode = val ? (camera_mode | 0x8U) : (camera_mode & ~0x8U);
                break;
            case 5:
                camera_mode = val ? (camera_mode | 0x10U) : (camera_mode & ~0x10U);
                break;
            case 6:
                camera_mode = val ? (camera_mode | 0x20U) : (camera_mode & ~0x20U);
                break;
            case 7:
                camera_mode = val ? (camera_mode | 0x40U) : (camera_mode & ~0x40U);
                break;
            case 8:
                camera_mode = val ? (camera_mode | 0x80U) : (camera_mode & ~0x80U);
                break;
            case 9:
                camera_mode = val ? (camera_mode | 0x100U) : (camera_mode & ~0x100U);
                break;
            case 10:
                cmd.mmclk_ir = static_cast<unsigned int>(val);
                break;
            case 11:
                cmd.venc_size = static_cast<unsigned int>(val);
                break;
            default:
                ALOGE("unknown parameter %d", key);
                break;
        }
    }
    va_end(args);

    cmd.type = 1;
    cmd.camera_mode = camera_mode;
    int smi_scen = profileHelper.getSMIProfile(scenario);
    cmd.scen = (smi_scen == -1) ? 0 : smi_scen;

    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    runMmdvfsCmdLocked(&cmd);
    return static_cast<int>(cmd.ret);
}

extern "C" int mmdvfs_resovle_step_from_cmd(unsigned int cmd) {
    return static_cast<int>(cmd & 0xffU);
}

extern "C" int mmdvfs_resovle_mmclk_from_cmd(unsigned int cmd) {
    return static_cast<int>((cmd >> 8) & 0xffU);
}

extern "C" int mmdvfs_get_current_mmclk_step(void) {
    MTK_MMDVFS_CMD cmd{};
    cmd.type = 2;
    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    runMmdvfsCmdLocked(&cmd);
    return static_cast<int>(cmd.ret);
}

extern "C" int mmdvfs_get_current_step(void) {
    return mmdvfs_get_current_mmclk_step() & 0xff;
}

extern "C" int mmdvfs_get_current_mmclk(void) {
    return (mmdvfs_get_current_mmclk_step() >> 8) & 0xff;
}

extern "C" void mmdvfs_platform_config(int boost_disable, int ddr_type) {
    MTK_MMDVFS_CMD cmd{};
    cmd.type = 3;
    cmd.boost_disable = static_cast<unsigned int>(boost_disable);
    cmd.ddr_type = static_cast<unsigned int>(ddr_type);
    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    runMmdvfsCmdLocked(&cmd);
}

extern "C" int mmdvfs_direct_mmclk_step_set(int scenario, int step, int mmclk) {
    MTK_MMDVFS_CMD cmd{};
    cmd.type = 4;
    cmd.scen = scenario;
    cmd.step = (static_cast<unsigned int>(step) & 0xffU) |
               ((static_cast<unsigned int>(mmclk) & 0xffU) << 8);
    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    if (runMmdvfsCmdLocked(&cmd) < 0) {
        return -1;
    }
    return static_cast<int>(cmd.ret);
}

extern "C" int mmdvfs_vpu_step_set(int step) {
    MTK_MMDVFS_CMD cmd{};
    cmd.type = 10;
    cmd.scen = 0;
    cmd.camera_mode = static_cast<unsigned int>(step);
    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    if (runMmdvfsCmdLocked(&cmd) < 0) {
        return -1;
    }
    return static_cast<int>(cmd.ret);
}

extern "C" int mmdvfs_vpu_step_get(void) {
    MTK_MMDVFS_CMD cmd{};
    cmd.type = 11;
    cmd.scen = 0;
    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    if (runMmdvfsCmdLocked(&cmd) < 0) {
        return -1;
    }
    return static_cast<int>(cmd.ret);
}

extern "C" int mmqos_scen_change(unsigned int scen, bool is_on) {
    std::lock_guard<std::mutex> lock(gMmdvfsLock);
    if (gMmqosScenFd < 0) {
        gMmqosScenFd = openSysfsWithFallback(kMmqosScenPrimaryPath, kMmqosScenFallbackPath);
        if (gMmqosScenFd < 0) {
            return -1;
        }
    }

    char buf[6]{};
    int len = snprintf(buf, sizeof(buf), "%u %u", scen, is_on ? 1U : 0U);
    if (len < 0 || static_cast<size_t>(len) >= sizeof(buf)) {
        ALOGE("wrong scen (%u, %u)", scen, is_on ? 1U : 0U);
        return -1;
    }

    if (write(gMmqosScenFd, buf, static_cast<size_t>(len) + 1) < 0) {
        ALOGE("write mtk_mmqos_scen failed: %s", strerror(errno));
        close(gMmqosScenFd);
        gMmqosScenFd = -1;
        return -1;
    }
    return 0;
}

extern "C" int mmdvfs_qos_set(int count, ...) {
    std::lock_guard<std::mutex> lock(gMmdvfsLock);

    if (count >= 1 && count <= 5) {
        va_list args;
        va_start(args, count);
        for (int i = 0; i < count; ++i) {
            const auto* src = va_arg(args, const MmdvfsCamWorkLoad*);
            if (src == nullptr) {
                continue;
            }
            MmdvfsCamWorkLoad* slot = nullptr;
            for (int s = 0; s < 5; ++s) {
                if (gCamSlots[s] == nullptr) {
                    gCamSlots[s] = static_cast<MmdvfsCamWorkLoad*>(malloc(sizeof(MmdvfsCamWorkLoad)));
                    slot = gCamSlots[s];
                    break;
                }
                if (gCamSlots[s]->cam_id == src->cam_id) {
                    slot = gCamSlots[s];
                    break;
                }
            }
            if (slot != nullptr) {
                *slot = *src;
            }
        }
        va_end(args);
    }

    double sum_bytes_per_sec = 0.0;
    for (int s = 0; s < 5; ++s) {
        const MmdvfsCamWorkLoad* cam = gCamSlots[s];
        if (cam == nullptr) {
            break;
        }

        const double factor = (cam->vb_ratio == 1.0) ? 1.0 : (1.0 / (1.0 - cam->vb_ratio));
        const uint32_t fps_clamped = (cam->sen_fps < 30U) ? cam->sen_fps : 30U;
        const double fps = static_cast<double>(cam->sen_fps);
        const double fps_c = static_cast<double>(fps_clamped);
        const double sen_size = static_cast<double>(cam->sen_size);

        const double table_base = cam->is_smvr ? 1000000.0 : 3000000.0;
        const double ccu_r_base = cam->is_smvr ? 1500000.0 : 2000000.0;
        const double vb_min = cam->is_smvr ? 0.1 : 0.3;
        const double rawi_bpp = cam->is_smvr ? 0.0 : 1.25;
        const double cap_bpp = cam->is_smvr ? 0.0 : cam->raw_bbp;
        const double yuv_coef = cam->is_smvr ? 500000.0 : 5000000.0;

        const double yuv = cam->yuv ? (factor * (yuv_coef * fps)) : 0.0;
        const double rawi = cam->rawi ? (factor * (rawi_bpp * sen_size * fps)) : 0.0;
        const double aa = (cam->vb_time == vb_min) ? 0.0 : (1536.0 / (cam->vb_time - vb_min));
        const double table = table_base * fps * factor;
        const double ccu = 2000000.0 * fps_c * factor;
        const double ccu_r = ccu_r_base * fps_c * factor;
        const double capture = cap_bpp * sen_size * fps * factor;
        const double cap_or_aa = (capture > aa) ? capture : aa;
        const double pd = static_cast<double>(cam->pd * cam->sen_fps) * factor;
        const double video = (static_cast<double>(cam->video) * 2.25 * fps) * factor;

        const double total = rawi + (yuv + (video + (pd + (ccu_r + (table + ccu) + cap_or_aa))));
        sum_bytes_per_sec += total;
    }

    const auto hrt_bw = static_cast<unsigned int>(sum_bytes_per_sec / 1000000.0);
    ALOGI("cal_cam_bw hrt bw=%u", hrt_bw);

    if (gSmiQosFd == -1) {
        gSmiQosFd = open(kSmiDevPath, O_RDONLY | O_CLOEXEC);
    }

    if (gSmiQosFd < 0) {
        if (gCamMaxBwFd < 0) {
            gCamMaxBwFd = openSysfsWithFallback(kCamMaxBwPrimaryPath, kCamMaxBwFallbackPath);
        }
        if (gCamMaxBwFd >= 0) {
            char buf[6]{};
            int len = snprintf(buf, sizeof(buf), "%u", hrt_bw);
            if (len >= 0 && static_cast<size_t>(len) < sizeof(buf)) {
                if (write(gCamMaxBwFd, buf, static_cast<size_t>(len) + 1) >= 0) {
                    return 0;
                }
                ALOGE("write camera_max_bw failed: %s", strerror(errno));
                close(gCamMaxBwFd);
                gCamMaxBwFd = -1;
            } else {
                ALOGE("wrong max_cam_bw:%u", hrt_bw);
            }
        }
    }

    MTK_MMDVFS_QOS_CMD cmd{0, hrt_bw, 0};
    if (gSmiQosFd < 0 || ioctl(gSmiQosFd, MTK_IOC_MMDVFS_QOS_CMD, &cmd) < 0) {
        ALOGE("MTK_IOC_MMDVFS_QOS_CMD failed: %s", strerror(errno));
        if (gSmiQosFd >= 0) {
            close(gSmiQosFd);
        }
        gSmiQosFd = -1;
        return -1;
    }
    return static_cast<int>(cmd.ret);
}
