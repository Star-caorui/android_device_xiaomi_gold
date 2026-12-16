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

#include <arpa/inet.h>
#include <cutils/properties.h>
#include <errno.h>
#include <ifcutils/ifc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOG_TAG "NetdagentFirewall"
#include "FirewallController.h"
#include "NetdagentUtils.h"
#include "log/log.h"

namespace android {
namespace netdagent {

static const char* NSIOT_WHITE_LIST[] = {
        "1.1.1.1",
        "1.2.3.4",
        NULL,
};

#define PRIOMARK1 "0x80000000"
#define PRIOMARK2 "0x40000000"

static int prio_cnt = 0;

const char* FirewallController::LOCAL_FILTER_INPUT = "fw_INPUT";               // AOSP chain
const char* FirewallController::LOCAL_FILTER_OUTPUT = "fw_OUTPUT";             // AOSP chain
const char* FirewallController::LOCAL_FILTER_OEMOUTPUT = "oem_out";            // AOSP chain
const char* FirewallController::LOCAL_MANGLE_POSTROUTING = "oem_mangle_post";  // AOSP chain
const char* FirewallController::LOCAL_NAT_PREROUTING = "oem_nat_pre";          // AOSP chain
const char* FirewallController::LOCAL_FILTER_FORWARD = "oem_fwd";              // AOSP chain
const char* FirewallController::FIREWALL_CTA_MOBILE = "oem_cta_mobile";
const char* FirewallController::FIREWALL_CTA_ALL = "oem_cta_all";
const char* FirewallController::FIREWALL_BGDATA = "oem_data";
const char* FirewallController::FIREWALL_PRIOU = "oem_priou";
const char* FirewallController::FIREWALL_PRIOT = "oem_priot";

bool FirewallController::openNsiotFlag = false;
bool FirewallController::openNsiotVolteFlag = false;

int FirewallController::setupIptablesHooks(void) {
    ALOGI("setupIptablesHooks done in oem_iptables_init\n");
    return 0;
}

int FirewallController::setUdpForwarding(const char* inInterface, const char* extInterface,
                                         const char* ipAddr) {
    struct in_addr s4;
    IptablesTarget target = V4;
    int res = 0;

    if (inInterface == NULL || extInterface == NULL || ipAddr == NULL) {
        ALOGE("setUdpForwarding: invalid args");
        return -1;
    }
    if ((0 != strncmp(extInterface, "cc", 2)) || (0 != strncmp(inInterface, "rndis", 5))) {
        ALOGE("setUdpForwarding: extInterface %s and inInterface %s is not permitted", extInterface,
              inInterface);
        return -1;
    }

    ALOGD("setUdpForwarding: %s-%s", inInterface, extInterface);

    if (inet_pton(AF_INET, ipAddr, &s4) != 1) {
        ALOGE("setUdpForwarding: invalid IPv4 address");
        return -1;
    }

    res |= execIptables(target, "-F", LOCAL_FILTER_FORWARD, NULL);
    res |= execIptables(target, "-I", LOCAL_FILTER_FORWARD, "-i", inInterface, "-o", extInterface,
                        "-j", "ACCEPT", NULL);
    res |= execIptables(target, "-I", LOCAL_FILTER_FORWARD, "-i", extInterface, "-o", inInterface,
                        "-j", "ACCEPT", NULL);
    res |= execIptables(target, "-t", "nat", "-F", LOCAL_NAT_PREROUTING, NULL);
    res |= execIptables(target, "-t", "nat", "-I", LOCAL_NAT_PREROUTING, "-i", extInterface, "-j",
                        "DNAT", "--to", ipAddr, NULL);

    return res;
}

int FirewallController::clearUdpForwarding(const char* inInterface, const char* extInterface) {
    IptablesTarget target = V4;
    int res = 0;

    if (inInterface == NULL || extInterface == NULL) {
        ALOGW("clearUdpForwarding: invalid args");
    } else {
        ALOGD("clearUdpForwarding: %s-%s", inInterface, extInterface);
    }
    res |= execIptables(target, "-F", LOCAL_FILTER_FORWARD, NULL);
    res |= execIptables(target, "-t", "nat", "-F", LOCAL_NAT_PREROUTING, NULL);
    property_set("vendor.net.rndis.client", "");
    return res;
}

int FirewallController::setNsiotFirewall(void) {
    int res = 0;
    IptablesTarget target = V4;
    const char** allowed_ip = NSIOT_WHITE_LIST;

    if (openNsiotFlag) {
        ALOGD("Nsiot already opened!");
        return 0;
    }
    if (openNsiotVolteFlag) {
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-m", "string", "--string", "spirent", "--algo", "bm", "-j",
                            "ACCEPT", NULL);
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-m", "string", "--string", "slp.rs.de", "--algo", "bm", "-j",
                            "ACCEPT", NULL);
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-m", "string", "--string", "3gppnetwork", "--algo", "bm", "-j",
                            "ACCEPT", NULL);
        res |= execIptables(V4V6, "-t", "filter", "-A", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-j", "DROP", NULL);
        while (*allowed_ip != NULL) {
            res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-d", *allowed_ip,
                                "-j", "ACCEPT", NULL);
            allowed_ip++;
        }
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-o", "cc+", "-j",
                            "DROP", NULL);
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-o", "ppp+", "-j",
                            "DROP", NULL);
    } else {
        res |= execIptables(V4V6, "-t", "filter", "-I", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-j", "DROP", NULL);
        res |= execIptables(target, "-t", "filter", "-I", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-m", "string", "--string", "spirent", "--algo", "bm", "-j",
                            "ACCEPT", NULL);
        res |= execIptables(target, "-t", "filter", "-I", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-m", "string", "--string", "slp.rs.de", "--algo", "bm", "-j",
                            "ACCEPT", NULL);
        res |= execIptables(target, "-t", "filter", "-I", FIREWALL_BGDATA, "-p", "udp", "--dport",
                            "53", "-m", "string", "--string", "3gppnetwork", "--algo", "bm", "-j",
                            "ACCEPT", NULL);
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_BGDATA, "-o", "ppp+", "-j",
                            "DROP", NULL);
    }
    openNsiotFlag = true;
    return res;
}

int FirewallController::clearNsiotFirewall(void) {
    int res = 0;
    IptablesTarget target = V4;

    if (openNsiotFlag) {
        res = execIptables(target, "-t", "filter", "-F", FIREWALL_BGDATA, NULL);
        openNsiotFlag = false;
    } else {
        ALOGE("clearNsiotFirewall invalid,openNsiotFlag = flase");
    }

    return res;
}

int FirewallController::setVolteNsiotFirewall(const char* iface) {
    int res = 0;
    IptablesTarget target = V4;

    if (iface == NULL) {
        ALOGE("setVolteNsiotFirewall: Error iface");
        return -1;
    }
    if (openNsiotVolteFlag) {
        ALOGD("VolteNsiot already opened!");
        return 0;
    }
    res |= execIptables(V4V6, "-t", "filter", "-I", FIREWALL_BGDATA, "-p", "udp", "--dport", "53",
                        "-m", "string", "--string", "xcap", "--algo", "bm", "-j", "ACCEPT", NULL);
    res |= execIptables(V4V6, "-t", "filter", "-I", FIREWALL_BGDATA, "-p", "udp", "--dport", "53",
                        "-m", "string", "--string", "bsf", "--algo", "bm", "-j", "ACCEPT", NULL);
    res |= execIptables(target, "-t", "filter", "-I", FIREWALL_BGDATA, "-o", iface, "-j", "ACCEPT",
                        NULL);
    openNsiotVolteFlag = true;
    return res;
}

int FirewallController::clearVolteNsiotFirewall(const char* iface) {
    IptablesTarget target = V4;
    if (iface == NULL) {
        ALOGE("clearVolteNsiotFirewall: Error iface");
        return -1;
    }
    if (openNsiotVolteFlag) {
        execIptables(target, "-t", "filter", "-D", FIREWALL_BGDATA, "-o", iface, "-j",
                     "ACCEPT", NULL);
        execIptables(V4V6, "-t", "filter", "-D", FIREWALL_BGDATA, "-p", "udp", "--dport",
                     "53", "-m", "string", "--string", "xcap", "--algo", "bm", "-j",
                     "ACCEPT", NULL);
        execIptables(V4V6, "-t", "filter", "-D", FIREWALL_BGDATA, "-p", "udp", "--dport",
                     "53", "-m", "string", "--string", "bsf", "--algo", "bm", "-j", "ACCEPT",
                     NULL);
        openNsiotVolteFlag = false;
    }
    return 0;
}

int FirewallController::getUsbClientIp(const char* iface) {
    const char* file_path = "/proc/net/arp";
    char rawaddrstr[20];
    char tempaddrstr[20];
    char flag[10];
    char arp_line[128];
    char netdev[20];
    unsigned int line, found;
    FILE* f = fopen(file_path, "r");
    if (!f) {
        ALOGE("open file:%s failed\n", file_path);
        return -errno;
    }
    memset(rawaddrstr, 0, sizeof(rawaddrstr));
    memset(tempaddrstr, 0, sizeof(tempaddrstr));
    memset(arp_line, 0, sizeof(arp_line));
    line = 0;
    found = 0;
    while (fgets(arp_line, sizeof(arp_line), f) != NULL) {
        if (line == 0) {
            ALOGD("arp head: %s", arp_line);
        } else {
            if (sscanf(arp_line, "%16s %*8s %8s %*18s %*16s %16s", rawaddrstr, flag, netdev) == 3) {
                ALOGD("IP addr = %s, flag=%s, dev=%s\n", rawaddrstr, flag, netdev);
                if (0 == strncmp(netdev, "rndis", 5) || 0 == strncmp(netdev, "mdbr", 4)) {
                    snprintf(tempaddrstr, sizeof(tempaddrstr), "%s", rawaddrstr);
                    found = 1;
                    if (0 == strncmp(flag, "0x2", 3)) {
                        ALOGI("find rndis client: %s\n", tempaddrstr);
                        break;
                    }
                }
            }
            memset(rawaddrstr, 0, sizeof(rawaddrstr));
        }
        line++;
    }
    fclose(f);
    if (found == 1) {
        property_set("vendor.net.rndis.client", tempaddrstr);
    } else {
        ALOGW("can't find %s client!", iface);
    }
    return 0;
}

int FirewallController::setInterfaceForChainRule(const char* iface, ChildChain chain,
                                                 FirewallRule rule) {
    const char* op;
    const char* target;

    if (!isIfaceName(iface)) {
        errno = ENOENT;
        return -1;
    }

    int res = 0;
    switch (chain) {
        case DOZABLE:
        case POWERSAVE:
            target = "RETURN";
            op = (rule == ALLOW) ? "-I" : "-D";
            res |= execIptables(V4V6, op, LOCAL_FILTER_INPUT, "-i", iface, "-j", target, NULL);
            res |= execIptables(V4V6, op, LOCAL_FILTER_OUTPUT, "-o", iface, "-j", target, NULL);
            break;
        default:
            ALOGW("UnSupport child chain: %d", chain);
            break;
    }
    return res;
}

int FirewallController::setUidFwRule(int uid, FirewallChinaRule chain, FirewallRule rule) {
    char uidStr[16];
    int res = 0;
    const char* op = (rule == ALLOW) ? "-I" : "-D";
    const char* fwChain = (chain == MOBILE) ? FIREWALL_CTA_MOBILE : FIREWALL_CTA_ALL;

    snprintf(uidStr, sizeof(uidStr), "%d", uid);

    res |= execIptables(V4, op, fwChain, "-m", "owner", "--uid-owner", uidStr, "-j", "DROP", NULL);
    res |= execIptables(V6, op, fwChain, "-m", "owner", "--uid-owner", uidStr, "-j", "DROP", NULL);

    return res;
}

int FirewallController::clearFwChain(const char* chain) {
    int res = 0;

    if (chain != NULL) {
        if (strlen(chain) > 0) {
            res |= execIptables(V4V6, "-F", chain, NULL);
        } else {
            ALOGD("Clear all chain");
            res |= execIptables(V4V6, "-F", NULL);
        }
    } else {
        ALOGE("Chain is NULL");
    }

    return res;
}

int FirewallController::setPlmnIfaceRule(const char* channel, int iface_mask, FirewallRule rule) {
    int res = 0;
    char iface[IFNAMSIZ];

    if (!isIfaceName(channel)) {
        ALOGI("setPlmnIfaceRule: %s is not interface name", channel);
        return -1;
    }

    if (strncmp(channel, "cc", 2)) {
        ALOGI("setPlmnIfaceRule: %s channel is not supported", channel);
        return -1;
    }

    const char* op = (rule == ALLOW) ? "-I" : "-D";

    for (unsigned int i = 0; i < 32; i++) {
        if (static_cast<uint32_t>(iface_mask) & (1U << i)) {
            int len = snprintf(iface, sizeof(iface), "%s%u", channel, i);
            if (len < 0 || static_cast<size_t>(len) >= sizeof(iface)) {
                ALOGE("setPlmnIfaceRule: %s%u snprintf length %d fail.", channel, i, len);
                return -1;
            }
            res |= execIptables(V4V6, "-t", "mangle", op, LOCAL_MANGLE_POSTROUTING, "-o", iface,
                                "-j", "DROP", NULL);
        }
    }
    return res;
}

int FirewallController::setpriorityuid(int uid) {
    char uidStr[16];
    int res = 0;
    if (!prio_cnt) ifc_enable_ack_prio(false);
    prio_cnt++;
    snprintf(uidStr, sizeof(uidStr), "%d", uid);
    res |= execIptables(V4V6, "-t", "filter", "-A", FIREWALL_PRIOU, "-m", "owner", "--uid-owner",
                        uidStr, "-j", "MARK", "--set-mark", PRIOMARK1, NULL);
    return res;
}

int FirewallController::clearpriorityuid(int uid) {
    char uidStr[16];
    int res = 0;
    if (prio_cnt > 0) prio_cnt--;
    if (!prio_cnt) ifc_enable_ack_prio(true);
    snprintf(uidStr, sizeof(uidStr), "%d", uid);
    res |= execIptables(V4V6, "-D", FIREWALL_PRIOU, "-t", "filter", "-m", "owner", "--uid-owner",
                        uidStr, "-j", "MARK", "--set-mark", PRIOMARK1, NULL);
    return res;
}

int FirewallController::clearpriorityuidall() {
    int res = 0;
    if (!prio_cnt) ifc_enable_ack_prio(true);
    res |= execIptables(V4V6, "-F", FIREWALL_PRIOU, "-t", "filter", NULL);
    return res;
}

int FirewallController::setprioritytoup(const char* src_ip, const char* src_port,
                                        const char* dst_ip, const char* dst_port,
                                        const char* protocol) {
    int res = 0;
    if (!prio_cnt) ifc_enable_ack_prio(false);
    prio_cnt++;
    IptablesTarget target = strchr(src_ip, ':') ? V6 : V4;
    if (!strcmp(src_port, "none") && !strcmp(dst_port, "none"))
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "-d", dst_ip, "-j", "MARK", "--set-mark", PRIOMARK2, NULL);
    else if (!strcmp(src_port, "none"))
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "-d", dst_ip, "--dport", dst_port, "-j", "MARK", "--set-mark",
                            PRIOMARK2, NULL);
    else if (!strcmp(dst_port, "none"))
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "--sport", src_port, "-d", dst_ip, "-j", "MARK", "--set-mark",
                            PRIOMARK2, NULL);
    else
        res |= execIptables(target, "-t", "filter", "-A", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "--sport", src_port, "-d", dst_ip, "--dport", dst_port, "-j",
                            "MARK", "--set-mark", PRIOMARK2, NULL);
    return res;
}

int FirewallController::clearprioritytoup(const char* src_ip, const char* src_port,
                                          const char* dst_ip, const char* dst_port,
                                          const char* protocol) {
    int res = 0;
    if (prio_cnt > 0) prio_cnt--;
    if (!prio_cnt) ifc_enable_ack_prio(true);
    IptablesTarget target = strchr(src_ip, ':') ? V6 : V4;
    if (!strcmp(src_port, "none") && !strcmp(dst_port, "none"))
        res |= execIptables(target, "-t", "filter", "-D", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "-d", dst_ip, "-j", "MARK", "--set-mark", PRIOMARK2, NULL);
    else if (!strcmp(src_port, "none"))
        res |= execIptables(target, "-t", "filter", "-D", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "-d", dst_ip, "--dport", dst_port, "-j", "MARK", "--set-mark",
                            PRIOMARK2, NULL);
    else if (!strcmp(dst_port, "none"))
        res |= execIptables(target, "-t", "filter", "-D", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "--sport", src_port, "-d", dst_ip, "-j", "MARK", "--set-mark",
                            PRIOMARK2, NULL);
    else
        res |= execIptables(target, "-t", "filter", "-D", FIREWALL_PRIOT, "-p", protocol, "-s",
                            src_ip, "--sport", src_port, "-d", dst_ip, "--dport", dst_port, "-j",
                            "MARK", "--set-mark", PRIOMARK2, NULL);
    return res;
}

int FirewallController::clearprioritytoupall() {
    int res = 0;
    if (!prio_cnt) ifc_enable_ack_prio(true);
    res |= execIptables(V4V6, "-F", FIREWALL_PRIOT, "-t", "filter", NULL);
    return res;
}

}  // namespace netdagent
}  // namespace android
