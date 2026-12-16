/*
 * Copyright (C) 2016 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __SYSENV_UTIL_H___
#define __SYSENV_UTIL_H___

#ifdef __cplusplus
extern "C" {
#endif

#define SYSENV_LOG_TAG "SYSENV"
#include <log/log.h>

#define ERR_LOG(format, args...) \
    ALOGE("[%s]%s():%d , " format, SYSENV_LOG_TAG, __FUNCTION__, __LINE__, ##args)

#define WARN_LOG(format, args...) \
    ALOGW("[%s]%s():%d , " format, SYSENV_LOG_TAG, __FUNCTION__, __LINE__, ##args)

#define INFO_LOG(format, args...) \
    ALOGI("[%s]%s():%d , " format, SYSENV_LOG_TAG, __FUNCTION__, __LINE__, ##args)

#define DEBUG_LOG(format, args...) \
    ALOGD("[%s]%s():%d , " format, SYSENV_LOG_TAG, __FUNCTION__, __LINE__, ##args)

#define CFG_ENV_SIZE 0x4000 /* 16KB */
#define CFG_ENV_RW_OFFSET 0x20000
#define CFG_ENV_RO_OFFSET 0x24000

#define CFG_ENV_DATA_SIZE                                                         \
    (CFG_ENV_SIZE - sizeof(g_env[area].checksum) - sizeof(g_env[area].sig_head) - \
     sizeof(g_env[area].sig_tail))
#define CFG_ENV_DATA_OFFSET (sizeof(g_env[area].sig_head))
#define CFG_ENV_SIG_1_OFFSET \
    (CFG_ENV_SIZE - sizeof(g_env[area].checksum) - sizeof(g_env[area].sig_tail))
#define CFG_ENV_CHECKSUM_OFFSET (CFG_ENV_SIZE - sizeof(g_env[area].checksum))

#define ENV_SIG "ENV_v1"

struct env_struct {
    char sig_head[8];
    char* env_data;
    char sig_tail[8];
    int checksum;
};

enum {
    SYSENV_RW_AREA = 0,
    SYSENV_RO_AREA,
    SYSENV_AREA_MAX,
};

extern struct env_struct g_env[SYSENV_AREA_MAX];

const char* sysenv_get(const char* name);
const char* sysenv_get_static(const char* name);
int sysenv_set(const char* name, const char* value);
int sysenv_set_static(const char* name, const char* value);
char* sysenv_get_all(int area);

#ifdef __cplusplus
}
#endif

#endif /* __SYSENV_UTIL_H___ */
