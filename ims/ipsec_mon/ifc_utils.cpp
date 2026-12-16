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

#define LOG_TAG "mtk_ifc"

#include "ifc_utils.h"

#include <errno.h>
#include <linux/if.h>
#include <linux/sockios.h>
#include <log/log.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#define SIOCSTXQSTATE (SIOCDEVPRIVATE + 0)

int ifc_set_txq_state(const char* ifname, int state) {
    struct ifreq ifr;
    int ret, ctl_sock;

    memset(&ifr, 0, sizeof(ifr));
    strlcpy(ifr.ifr_name, ifname, IFNAMSIZ);
    ifr.ifr_ifru.ifru_ivalue = state;

    ctl_sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (ctl_sock < 0) {
        ALOGE("create ctl socket failed\n");
        return -1;
    }

    ret = ioctl(ctl_sock, SIOCSTXQSTATE, &ifr);
    if (ret < 0) {
        ALOGE("ifc_set_txq_state failed, err:%d(%s)\n", errno, strerror(errno));
    } else {
        ALOGI("ifc_set_txq_state as %d, ret: %d\n", state, ret);
    }

    close(ctl_sock);
    return ret;
}
