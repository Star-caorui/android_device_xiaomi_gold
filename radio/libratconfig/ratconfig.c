/*
 * Copyright (C) 2021 The Android Open Source Project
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

#define LOG_TAG "RatConfigC"

#include <cutils/properties.h>
#include <fcntl.h>
#include <log/log.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

#include "ratconfig.h"

#define TRUE 1
#define FALSE 0

/* Must stay in sync with RatConfiguration.java */
#define PROPERTY_BUILD_RAT_CONFIG "ro.vendor.mtk_protocol1_rat_config"
#define PROPERTY_RAT_CONFIG "ro.vendor.mtk_ps1_rat"
#define PROPERTY_IS_USING_DEFAULT_CONFIG "ro.boot.opt_using_default"

#define CDMA "C"
#define LteFdd "Lf"
#define LteTdd "Lt"
#define WCDMA "W"
#define TDSCDMA "T"
#define GSM "G"
#define NR "N"

#define MASK_NR (1 << 6)
#define MASK_CDMA (1 << 5)
#define MASK_LteFdd (1 << 4)
#define MASK_LteTdd (1 << 3)
#define MASK_WCDMA (1 << 2)
#define MASK_TDSCDMA (1 << 1)
#define MASK_GSM (1)

static unsigned int max_rat = 0x0;
static int max_rat_initialized = FALSE;
static unsigned int actived_rat = 0x0;
static int is_default_config = 1;

static unsigned int ratToBitmask(const char* rat);
static unsigned int getMaxRat(void);
static int checkRatConfig(unsigned int iRat);
static unsigned int getRatConfig(void);

static unsigned int ratToBitmask(const char* rat) {
    unsigned int iRat = 0x0;
    if (strstr(rat, CDMA) != NULL) {
        iRat |= MASK_CDMA;
    }
    if (strstr(rat, LteFdd) != NULL) {
        iRat |= MASK_LteFdd;
    }
    if (strstr(rat, LteTdd) != NULL) {
        iRat |= MASK_LteTdd;
    }
    if (strstr(rat, WCDMA) != NULL) {
        iRat |= MASK_WCDMA;
    }
    if (strstr(rat, TDSCDMA) != NULL) {
        iRat |= MASK_TDSCDMA;
    }
    if (strstr(rat, GSM) != NULL) {
        iRat |= MASK_GSM;
    }
    if (strstr(rat, NR) != NULL) {
        iRat |= MASK_NR;
    }
    return iRat;
}

static unsigned int getMaxRat(void) {
    if (!max_rat_initialized) {
        char rat[PROPERTY_VALUE_MAX];
        int mIsDefault = 1;
        property_get(PROPERTY_BUILD_RAT_CONFIG, rat, "");
        ALOGD("getMaxRat: initial %s", rat);
        max_rat = ratToBitmask(rat);
        property_get(PROPERTY_IS_USING_DEFAULT_CONFIG, rat, "1");
        mIsDefault = atoi(rat);
        is_default_config = (mIsDefault != 0) ? 1 : 0;
        max_rat_initialized = TRUE;
    }
    return max_rat;
}

static int checkRatConfig(unsigned int iRat) {
    unsigned int maxrat = getMaxRat();
    if ((iRat | maxrat) == maxrat) {
        return TRUE;
    } else {
        ALOGD("checkRatConfig: not supported (%X/%X)", iRat, maxrat);
        return FALSE;
    }
}

static unsigned int getRatConfig(void) {
    char rat[PROPERTY_VALUE_MAX] = "";
    unsigned int default_rat_config = getMaxRat();
    if (default_rat_config == 0) {
        actived_rat = 0;
        return actived_rat;
    }
    if (is_default_config) {
        actived_rat = default_rat_config;
        return actived_rat;
    }
    property_get(PROPERTY_RAT_CONFIG, rat, "");
    if (strlen(rat) > 0) {
        actived_rat = ratToBitmask(rat);
        if (checkRatConfig(actived_rat) == FALSE) {
            ALOGD("getRatConfig: illegal value of PROPERTY_RAT_CONFIG, set max");
            actived_rat = getMaxRat();
        }
    } else {
        ALOGD("getRatConfig: active rat is not exist, initialize");
        actived_rat = getMaxRat();
    }
    return actived_rat;
}

__attribute__((visibility("default"))) int RatConfig_isC2kSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_CDMA) == MASK_CDMA ? TRUE : FALSE;
}

__attribute__((visibility("default"))) int RatConfig_isLteFddSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_LteFdd) == MASK_LteFdd ? TRUE : FALSE;
}

__attribute__((visibility("default"))) int RatConfig_isLteTddSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_LteTdd) == MASK_LteTdd ? TRUE : FALSE;
}

__attribute__((visibility("default"))) int RatConfig_isWcdmaSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_WCDMA) == MASK_WCDMA ? TRUE : FALSE;
}

__attribute__((visibility("default"))) int RatConfig_isTdscdmaSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_TDSCDMA) == MASK_TDSCDMA ? TRUE : FALSE;
}

__attribute__((visibility("default"))) int RatConfig_isGsmSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_GSM) == MASK_GSM ? TRUE : FALSE;
}

__attribute__((visibility("default"))) int RatConfig_isNrSupported(void) {
    return (getMaxRat() & getRatConfig() & MASK_NR) == MASK_NR ? TRUE : FALSE;
}
