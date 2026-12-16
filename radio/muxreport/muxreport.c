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

#define LOG_TAG "RIL_Mux"

#include <cutils/properties.h>
#include <errno.h>
#include <fcntl.h>
#include <log/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "hardware/ccci_intf.h"

#define RESET_MODE_ASSERT 1
#define RESET_MODE_RESET 2
#define STOP_MD 3
#define START_MD 4
#define RESET_MODE_ASSERT_MD2 5
#define RESET_MODE_RESET_MD2 6
#define STOP_MD2 7
#define START_MD2 8
#define PID_WAIT_MIN 9

static int isMD1Enabled(void) {
    char prop_value[PROPERTY_VALUE_MAX] = {0};
    property_get("ro.vendor.mtk_protocol1_rat_config", prop_value, "");
    return (strlen(prop_value) > 0 && strcmp(prop_value, "no") != 0) ? 1 : 0;
}

static int isMD2Enabled(void) {
    char prop_value[PROPERTY_VALUE_MAX] = {0};
    property_get("ro.vendor.mtk_md2_support", prop_value, "0");
    return (atoi(prop_value) > 0) ? 1 : 0;
}

static int isMD5Enabled(void) {
    char prop_value[PROPERTY_VALUE_MAX] = {0};
    property_get("ro.vendor.mtk_md5_support", prop_value, "0");
    return (atoi(prop_value) > 0) ? 1 : 0;
}

static int ctl_modem(unsigned int request, int index) {
    int ret_ioctl_val = -1;
    int reset_parm = -1;
    int ccci_sys_fd = -1;
    char dev_node[32] = {0};
    const char* node = NULL;

    switch (index) {
        case RESET_MODE_ASSERT:
        case RESET_MODE_RESET:
        case STOP_MD:
        case START_MD:
            if (isMD1Enabled()) {
                node = ccci_get_node_name(USR_MUXR_IOCTL, MD_SYS1);
                if (!node) {
                    ALOGE("[muxreport] Failed to resolve MD1 IOCTL node");
                    return -1;
                }
                snprintf(dev_node, sizeof(dev_node), "%s", node);
                ALOGD("[muxreport] MD1 IOCTL [%s, %u, %d]", dev_node, request, index);
            } else if (isMD5Enabled()) {
                node = ccci_get_node_name(USR_MUXR_IOCTL, MD_SYS5);
                if (!node) {
                    ALOGE("[muxreport] Failed to resolve MD5 IOCTL node");
                    return -1;
                }
                snprintf(dev_node, sizeof(dev_node), "%s", node);
                ALOGD("[muxreport] MD5 IOCTL [%s, %u, %d]", dev_node, request, index);
            } else {
                ALOGD("[muxreport] Invalid MD option! request: %u, index: %d", request, index);
                return -1;
            }
            break;
        case RESET_MODE_ASSERT_MD2:
        case RESET_MODE_RESET_MD2:
        case STOP_MD2:
        case START_MD2:
            if (isMD2Enabled()) {
                node = ccci_get_node_name(USR_MUXR_IOCTL, MD_SYS2);
                if (!node) {
                    ALOGE("[muxreport] Failed to resolve MD2 IOCTL node");
                    return -1;
                }
                snprintf(dev_node, sizeof(dev_node), "%s", node);
                ALOGD("[muxreport] MD2 IOCTL [%s, %u, %d]", dev_node, request, index);
            } else if (isMD5Enabled()) {
                node = ccci_get_node_name(USR_MUXR_IOCTL, MD_SYS5);
                if (!node) {
                    ALOGE("[muxreport] Failed to resolve MD5 IOCTL node");
                    return -1;
                }
                snprintf(dev_node, sizeof(dev_node), "%s", node);
                ALOGD("[muxreport] MD5 IOCTL [%s, %u, %d]", dev_node, request, index);
            } else {
                ALOGD("[muxreport] Invalid MD option! request: %u, index: %d", request, index);
                return -1;
            }
            break;
        default:
            ALOGD("[muxreport] Not supported request and index [%u, %d]", request, index);
            return -1;
    }

    ccci_sys_fd = open(dev_node, O_RDWR | O_NONBLOCK);
    if (ccci_sys_fd < 0) {
        ALOGE("id=%d with index=%d, errno: %d", ccci_sys_fd, index, errno);
        return -1;
    }

    ret_ioctl_val = ioctl(ccci_sys_fd, request, &reset_parm);
    ALOGD("ret_val=%d with index=%d", ret_ioctl_val, index);

    close(ccci_sys_fd);
    return ret_ioctl_val;
}

int main(int argc, char* argv[]) {
    char prop_value[PROPERTY_VALUE_MAX] = {0};
    int usage_case = 0;

    if (argc > 1) {
        usage_case = atoi(argv[1]);
    } else {
        property_get("vendor.ril.mux.report.case", prop_value, "0");
        usage_case = atoi(prop_value);
    }

    ALOGD("[muxreport] Invoke mux app mechanism with case=%d (ppid=%d)\n", usage_case,
          (int)getppid());
    printf("Invoke mux app mechanism with case=%d\n", usage_case);

    if (usage_case >= PID_WAIT_MIN) {
        char mipc_val[PROPERTY_VALUE_MAX] = {0};
        int count = 0;
        property_get("ro.vendor.mtk_mipc_support", mipc_val, "0");

        while (getpgid((pid_t)usage_case) >= 0) {
            count++;
            ALOGE("[muxreport] TRM property sleep %d senconds\n", count);
            if (count == 61) {
                ALOGE("[muxreport] process(%d) is still alive, fail to reset\n", usage_case);
                return 0;
            }
            sleep(1);
        }

        property_set("vendor.ril.mux.report.case", "2");
        if (strcmp(mipc_val, "1") == 0) {
            property_set("vendor.ril.mtk.restart", "1");
        }
        usage_case = RESET_MODE_RESET;
    }

    if (usage_case == RESET_MODE_ASSERT || usage_case == RESET_MODE_RESET ||
        usage_case == STOP_MD || usage_case == RESET_MODE_ASSERT_MD2 ||
        usage_case == RESET_MODE_RESET_MD2) {
        property_get("vendor.ril.muxreport.run", prop_value, "0");
        if (strcmp(prop_value, "2") == 0) {
            ALOGE("[muxreport] RILD init not done\n");
            return 0;
        }
        if (strcmp(prop_value, "1") == 0) {
            ALOGE("[muxreport] TRM is still running\n");
            return 0;
        }
        property_set("vendor.ril.muxreport.run", "1");
    }

    ALOGD("MD info: MD1:%d MD2:%d MD5:%d\n", isMD1Enabled(), isMD2Enabled(), isMD5Enabled());
    if (isMD1Enabled() == 0 && isMD2Enabled() == 0 && isMD5Enabled() == 0) {
        ALOGD("[muxreport] Invoke mux app mechanism not supported due for WIFI only projects");
        return 0;
    }

    switch (usage_case) {
        case RESET_MODE_ASSERT:
            ctl_modem(CCCI_IOC_FORCE_MD_ASSERT, usage_case);
            break;
        case RESET_MODE_RESET:
            ctl_modem(CCCI_IOC_MD_RESET, usage_case);
            break;
        case STOP_MD:
        case STOP_MD2:
            printf("Stop modem\n");
            ctl_modem(CCCI_IOC_SEND_STOP_MD_REQUEST, usage_case);
            break;
        case START_MD:
        case START_MD2:
            printf("Start modem\n");
            ctl_modem(CCCI_IOC_SEND_START_MD_REQUEST, usage_case);
            break;
        case RESET_MODE_ASSERT_MD2:
            if (isMD2Enabled() || isMD5Enabled()) {
                ctl_modem(CCCI_IOC_FORCE_MD_ASSERT, usage_case);
            } else {
                ALOGD("[muxreport] Not support mux app mechanism with case=%d\n", usage_case);
                printf("Not support mux app mechanism with case=%d\n", usage_case);
            }
            break;
        case RESET_MODE_RESET_MD2:
            property_set("vendor.ril.mux.report.case", "6");
            ctl_modem(CCCI_IOC_MD_RESET, usage_case);
            break;
        default:
            if (argc > 1) printf("Invalid muxreport with case=%d", usage_case);
            ALOGD("[muxreport] Invalid muxreport with case=%d", usage_case);
            break;
    }
    return 0;
}
