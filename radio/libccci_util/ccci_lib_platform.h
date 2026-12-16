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

#ifndef __CCCI_LIB_PLATFORM_H__
#define __CCCI_LIB_PLATFORM_H__

#include <android/log.h>
#include <stdint.h>

#ifndef PROPERTY_KEY_MAX
#define PROPERTY_KEY_MAX 92
#endif

#ifndef PROPERTY_VALUE_MAX
#define PROPERTY_VALUE_MAX 92
#endif

#define LOGV(...)                                                          \
    do {                                                                   \
        __android_log_print(ANDROID_LOG_VERBOSE, "ccci_lib", __VA_ARGS__); \
    } while (0)

#define LOGD(...)                                                        \
    do {                                                                 \
        __android_log_print(ANDROID_LOG_DEBUG, "ccci_lib", __VA_ARGS__); \
    } while (0)

#define LOGI(...)                                                       \
    do {                                                                \
        __android_log_print(ANDROID_LOG_INFO, "ccci_lib", __VA_ARGS__); \
    } while (0)

#define LOGW(...)                                                       \
    do {                                                                \
        __android_log_print(ANDROID_LOG_WARN, "ccci_lib", __VA_ARGS__); \
    } while (0)

#define LOGE(...)                                                        \
    do {                                                                 \
        __android_log_print(ANDROID_LOG_ERROR, "ccci_lib", __VA_ARGS__); \
    } while (0)

void AB_image_get(char* buf);
int query_prj_cfg_setting_platform(char name[], char val[], int size);

int property_get(const char* key, char* value, const char* default_value);
int property_set(const char* key, const char* value);
int8_t property_get_bool(const char* key, int8_t default_value);
int32_t property_get_int32(const char* key, int32_t default_value);
int64_t property_get_int64(const char* key, int64_t default_value);
int property_list(void (*propfn)(const char* key, const char* value, void* cookie), void* cookie);

#endif /* __CCCI_LIB_PLATFORM_H__ */
