/*
 * Copyright (C) 2006 The Android Open Source Project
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

/*
 * Stock libccci_util.so exports libcutils property_* symbols directly in its
 * dynamic symbol table, and proprietary daemons (ccci_mdinit, ccci_rpcd)
 * bind against them via libccci_util.so without linking libcutils.so.
 */

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>

#include "ccci_lib_platform.h"

__attribute__((visibility("default")))
int property_set(const char* key, const char* value) {
    return __system_property_set(key, value);
}

__attribute__((visibility("default")))
int property_get(const char* key, char* value, const char* default_value) {
    int len = __system_property_get(key, value);
    if (len < 1) {
        if (default_value) {
            len = (int)strnlen(default_value, PROPERTY_VALUE_MAX - 1);
            memcpy(value, default_value, (size_t)len);
            value[len] = '\0';
        }
    }
    return len;
}

__attribute__((visibility("default")))
int8_t property_get_bool(const char* key, int8_t default_value) {
    if (!key) return default_value;

    int8_t result = default_value;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};

    int len = property_get(key, buf, "");
    if (len == 1) {
        char ch = buf[0];
        if (ch == '0' || ch == 'n') {
            result = 0;
        } else if (ch == '1' || ch == 'y') {
            result = 1;
        }
    } else if (len > 1) {
        if (!strcmp(buf, "no") || !strcmp(buf, "false") || !strcmp(buf, "off")) {
            result = 0;
        } else if (!strcmp(buf, "yes") || !strcmp(buf, "true") || !strcmp(buf, "on")) {
            result = 1;
        }
    }

    return result;
}

static intmax_t property_get_imax(const char* key, intmax_t lower_bound, intmax_t upper_bound,
                                  intmax_t default_value) {
    if (!key) return default_value;

    intmax_t result = default_value;
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    char* end = NULL;

    int len = property_get(key, buf, "");
    if (len > 0) {
        int tmp = errno;
        errno = 0;
        result = strtoimax(buf, &end, 0);
        if ((result == INTMAX_MIN || result == INTMAX_MAX) && errno == ERANGE) {
            result = default_value;
        } else if (result < lower_bound || result > upper_bound) {
            result = default_value;
        } else if (end == buf || *end != '\0') {
            result = default_value;
        }
        errno = tmp;
    }

    return result;
}

__attribute__((visibility("default")))
int64_t property_get_int64(const char* key, int64_t default_value) {
    return (int64_t)property_get_imax(key, INT64_MIN, INT64_MAX, default_value);
}

__attribute__((visibility("default")))
int32_t property_get_int32(const char* key, int32_t default_value) {
    return (int32_t)property_get_imax(key, INT32_MIN, INT32_MAX, default_value);
}

struct property_list_callback_data {
    void (*propfn)(const char* key, const char* value, void* cookie);
    void* cookie;
};

static void property_list_read_cb(void* cookie, const char* name, const char* value,
                                  uint32_t serial __attribute__((unused))) {
    struct property_list_callback_data* data = (struct property_list_callback_data*)cookie;
    data->propfn(name, value, data->cookie);
}

static void property_list_foreach_cb(const prop_info* pi, void* cookie) {
    __system_property_read_callback(pi, property_list_read_cb, cookie);
}

__attribute__((visibility("default")))
int property_list(void (*propfn)(const char* key, const char* value, void* cookie), void* cookie) {
    struct property_list_callback_data data = {propfn, cookie};
    return __system_property_foreach(property_list_foreach_cb, &data);
}
