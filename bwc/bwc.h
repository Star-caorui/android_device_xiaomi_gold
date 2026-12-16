/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <cstdint>

enum BWC_PROFILE_TYPE {
    BWCPT_NONE = 0,
    BWCPT_VIDEO_NORMAL = 1,
    BWCPT_VIDEO_RECORD_CAMERA = 2,
    BWCPT_VIDEO_RECORD = 3,
    BWCPT_VIDEO_PLAYBACK = 4,
    BWCPT_VIDEO_SWDEC_PLAYBACK = 5,
    BWCPT_VIDEO_SNAPSHOT = 6,
    BWCPT_VIDEO_TELEPHONY = 7,
    BWCPT_CAMERA_PREVIEW = 8,
    BWCPT_CAMERA_CAPTURE = 9,
    BWCPT_CAMERA_ZSD = 10,
    BWCPT_VIDEO_LIVE_PHOTO = 11,
    BWCPT_VIDEO_WIFI_DISPLAY = 12,
    BWCPT_VIDEO_RECORD_SLOWMOTION = 13,
    BWCPT_CAMERA_ICFP = 14,
    BWCPT_VIDEO_PLAYBACK_HIGH_FPS = 15,
    BWCPT_FORCE_MMDVFS = 16,
};

enum BWC_VCODEC_TYPE {
    BWCVT_NONE = 0,
};

struct BWC_SIZE {
    long w;
    long h;

    void LoadFromProperty(const char* property_name);
    void SetToProperty(const char* property_name) const;
};

struct BWC_INT {
    int value;

    void LoadFromProperty(const char* property_name);
    void SetToProperty(const char* property_name) const;
};

struct BWC_SETTING {
    BWC_SIZE sensor_size;
    BWC_SIZE vr_size;
    BWC_SIZE disp_size;
    BWC_SIZE tv_size;
    int fps;
    int venc_codec_type;
    int vdec_codec_type;

    unsigned long CalcThroughput_VR() const;
    unsigned long CalcThroughput_VT() const;
    void DumpInfo();
};

struct MTK_SMI_BWC_MM_INFO_USER {
    unsigned int flag;
    int concurrent_profile;
    int sensor_size[2];
    int video_record_size[2];
    int display_size[2];
    int tv_out_size[2];
    int fps;
    int video_encode_codec;
    int video_decode_codec;
    int hw_ovl_limit;
};

class BWCHelper {
  public:
    int set_bwc_mm_property(int prop_id, int value1, int value2);
    int get_bwc_mm_property(MTK_SMI_BWC_MM_INFO_USER* properties);
    int profile_add(MTK_SMI_BWC_MM_INFO_USER* properties, BWC_PROFILE_TYPE profile);
    int profile_remove(MTK_SMI_BWC_MM_INFO_USER* properties, BWC_PROFILE_TYPE profile);
    int profile_get(MTK_SMI_BWC_MM_INFO_USER* properties);
};

class BWC_MONITOR {
  public:
    BWC_MONITOR();
    ~BWC_MONITOR();

    int start();
    int stop();
    unsigned int get_smi_bw_state();
    unsigned int query_hwc_max_pixel();

  private:
    int mSmiFd;
};

class BWC {
  public:
    enum MODEM_SPEED_PROFILE {
        MSP_NORMAL = 0,
    };

    int Profile_Change(BWC_PROFILE_TYPE profile_type, bool is_enable);

    int SensorSize_Set(const BWC_SIZE& sensor_size);
    BWC_SIZE SensorSize_Get();

    int VideoRecordSize_Set(const BWC_SIZE& vr_size);
    BWC_SIZE VideoRecordSize_Get();

    int DisplaySize_Set(const BWC_SIZE& disp_size);
    BWC_SIZE DisplaySize_Get();

    int TvOutSize_Set(const BWC_SIZE& tv_size);
    BWC_SIZE TvOutSize_Get();

    int Fps_Set(int fps);
    int Fps_Get();

    int VideoEncodeCodec_Set(BWC_VCODEC_TYPE codec_type);
    BWC_VCODEC_TYPE VideoEncodeCodec_Get();

    int VideoDecodeCodec_Set(BWC_VCODEC_TYPE codec_type);
    BWC_VCODEC_TYPE VideoDecodeCodec_Get();

    void _Profile_Set(BWC_PROFILE_TYPE profile_type);
    void _Profile_Add(BWC_PROFILE_TYPE profile_type);
    void _Profile_Remove(BWC_PROFILE_TYPE profile_type);
    int _Profile_Get();

    int property_name_str_get(const char* subname, char* prop_name);
    int smi_bw_ctrl_set(BWC_PROFILE_TYPE profile_type, BWC_VCODEC_TYPE codec_type, bool b_on);
    int emi_bw_ctrl_set(BWC_PROFILE_TYPE profile_type, BWC_VCODEC_TYPE codec_type, bool b_on,
                        char* out_str);
    void emi_ddr_type_string_get(char* out_str, int len);
    int emi_ddr_type_get();
    int modem_speed_profile_set(MODEM_SPEED_PROFILE profile);
};

class BWCProfile {
  public:
    BWCProfile() : mBwcProfile(0), mSmiProfile(0), mEmiProfileStr(nullptr), mName(nullptr) {}
    BWCProfile(int bwc_profile, const char* name, int smi_profile, const char* emi_profile_str);

    int getBwcProfile();
    int getSMIProfile();
    const char* getEmiProfileStr();
    const char* getName();

  private:
    int mBwcProfile;
    int mSmiProfile;
    const char* mEmiProfileStr;
    const char* mName;
};

class BWCProfileAdapter {
  public:
    BWCProfileAdapter(BWCProfile* profiles, int total);

    BWCProfile* getProfile(int bwc_profile);
    int getSMIProfile(int bwc_profile);
    const char* getEmiProfileStr(int bwc_profile);
    const char* getName(int bwc_profile);
    void dump();

  private:
    BWCProfile* mProfiles;
    int mTotal;
    BWCProfile* mExtendProfiles;
    int mExtendTotal;
};

class BWCProfileHelper {
  public:
    BWCProfileHelper(BWCProfileAdapter* normal, BWCProfileAdapter* default_adapter);

    int getSMIProfile(int bwc_profile);
    const char* getEmiProfileStr(int bwc_profile);
    const char* getName(int bwc_profile);

  private:
    BWCProfileAdapter* mNormalAdapter;
    BWCProfileAdapter* mDefaultAdapter;
};

const char* BwcProfileType_GetStr(BWC_PROFILE_TYPE profile);

extern "C" {
int mmdvfs_set(int scenario, ...);
int mmdvfs_query(int scenario, ...);
int mmdvfs_resovle_step_from_cmd(unsigned int cmd);
int mmdvfs_resovle_mmclk_from_cmd(unsigned int cmd);
int mmdvfs_get_current_mmclk_step(void);
int mmdvfs_get_current_step(void);
int mmdvfs_get_current_mmclk(void);
void mmdvfs_platform_config(int boost_disable, int ddr_type);
int mmdvfs_direct_mmclk_step_set(int scenario, int step, int mmclk);
int mmdvfs_vpu_step_set(int step);
int mmdvfs_vpu_step_get(void);
int mmqos_scen_change(unsigned int scen, bool is_on);
int mmdvfs_qos_set(int count, ...);
}
