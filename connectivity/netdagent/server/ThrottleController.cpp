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

#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/pkt_sched.h>
#include <linux/rtnetlink.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOG_TAG "NetdagentThrottle"
#include "IptablesInterface.h"
#include "NetdagentUtils.h"
#include "ThrottleController.h"
#include "log/log.h"

namespace android {
namespace netdagent {

ThrottleController::ThrottleController() {
    mModemRx = -1;
    mModemTx = -1;
}

ThrottleController::~ThrottleController() {}

int ThrottleController::setInterfaceThrottle(const char* iface, int rxKbps, int txKbps) {
    char cmd[512];
    char ifn[65];

    memset(ifn, 0, sizeof(ifn));
    strncpy(ifn, iface, sizeof(ifn) - 1);

    if (txKbps == -1) {
        reset(ifn);
        return 0;
    }

    reset(ifn);

    snprintf(cmd, sizeof(cmd), "qdisc add dev %s root handle 1: htb default 1 r2q 1000", ifn);
    if (execTcCmd(cmd)) {
        ALOGE("Failed to add root qdisc (%s)", strerror(errno));
        goto fail;
    }

    snprintf(cmd, sizeof(cmd), "class add dev %s parent 1: classid 1:1 htb rate %dkbit", ifn,
             txKbps);
    if (execTcCmd(cmd)) {
        ALOGE("Failed to add egress throttling class (%s)", strerror(errno));
        goto fail;
    }

    if (rxKbps == -1) {
        ALOGI("setInterfaceThrottle success but NO RX, ifn = %s", ifn);
        return 0;
    }

    ifc_init();
    if (ifc_up("ifb0")) {
        int saved_errno = errno;
        ifc_close();
        ALOGE("Failed to up ifb0 (%s)", strerror(saved_errno));
        goto fail;
    }
    ifc_close();

    snprintf(cmd, sizeof(cmd), "qdisc add dev ifb0 root handle 1: htb default 1 r2q 1000");
    if (execTcCmd(cmd)) {
        ALOGE("Failed to add root ifb qdisc (%s)", strerror(errno));
        goto fail;
    }

    snprintf(cmd, sizeof(cmd), "class add dev ifb0 parent 1: classid 1:1 htb rate %dkbit", rxKbps);
    if (execTcCmd(cmd)) {
        ALOGE("Failed to add ingress throttling class (%s)", strerror(errno));
        goto fail;
    }

    snprintf(cmd, sizeof(cmd), "qdisc add dev %s ingress", ifn);
    if (execTcCmd(cmd)) {
        ALOGE("Failed to add ingress qdisc (%s)", strerror(errno));
        goto fail;
    }

    snprintf(cmd, sizeof(cmd),
             "filter add dev %s parent ffff: protocol ip prio 10 u32 match "
             "u32 0 0 flowid 1:1 action mirred egress redirect dev ifb0",
             ifn);
    if (execTcCmd(cmd)) {
        ALOGE("Failed to add ifb filter (%s)", strerror(errno));
        goto fail;
    }

    ALOGI("setInterfaceThrottle success, ifn = %s", ifn);

    return 0;
fail:
    reset(ifn);
    return -1;
}

void ThrottleController::reset(const char* iface) {
    char cmd[128];

    ALOGI("reset %s qdisc", iface);

    snprintf(cmd, sizeof(cmd), "qdisc del dev %s root", iface);
    if (execTcCmd(cmd)) {
        ALOGE("Fail to execute %s", cmd);
        return;
    }
    snprintf(cmd, sizeof(cmd), "qdisc del dev %s ingress", iface);
    if (execTcCmd(cmd)) {
        ALOGE("Fail to execute %s", cmd);
        return;
    }
    snprintf(cmd, sizeof(cmd), "qdisc del dev ifb0 root");
    if (execTcCmd(cmd)) {
        ALOGE("Fail to execute %s", cmd);
        return;
    }
}

int ThrottleController::getInterfaceRxThrottle(const char* iface, int* rx) {
    ALOGI("getInterfaceRxThrottle %s", iface);
    *rx = 0;
    return 0;
}

int ThrottleController::getInterfaceTxThrottle(const char* iface, int* tx) {
    ALOGI("getInterfaceTxThrottle %s", iface);
    *tx = 0;
    return 0;
}

int ThrottleController::getModemRxThrottle(int* rx) {
    *rx = mModemRx;
    return 0;
}

int ThrottleController::getModemTxThrottle(int* tx) {
    *tx = mModemTx;
    return 0;
}

int ThrottleController::setModemThrottle(int rxKbps, int txKbps) {
    unsigned int n = 0;
    unsigned int mask = 0;
    int idx = 0;
    unsigned int up = 0;
    const char* iface_list[] = {"ccmni0", "ccmni1", "ccmni2", 0};

    mModemRx = rxKbps;
    mModemTx = txKbps;
    ifc_init();
    while (iface_list[idx] != 0) {
        up = 0;
        ifc_is_up(iface_list[idx], &up);
        if (up == 1) {
            n++;
            mask |= (1U << idx);
            ALOGD("%s is up, n = %d, mask = 0x%x", iface_list[idx], n, mask);
        }
        idx++;
    }
    ifc_close();
    if (n == 0) {
        ALOGE("setModemThrottle: no modem interface is up !");
        return -1;
    }
    if (rxKbps >= 0) rxKbps = rxKbps / static_cast<int>(n);
    if (txKbps >= 0) txKbps = txKbps / static_cast<int>(n);

    idx = 0;
    while (iface_list[idx] != 0) {
        if (mask & (1U << idx)) {
            ALOGD("setModemThrottle for %s: rx %d, tx %d !", iface_list[idx], rxKbps, txKbps);
            setInterfaceThrottle(iface_list[idx], rxKbps, txKbps);
        }
        idx++;
    }

    return 0;
}

int ThrottleController::updateModemThrottle() {
    if (mModemRx < 0 && mModemTx < 0) {
        ALOGW("updateModemThrottle warning: rx %d, tx %d !", mModemRx, mModemTx);
        return -1;
    }
    return setModemThrottle(mModemRx, mModemTx);
}

}  // namespace netdagent
}  // namespace android
