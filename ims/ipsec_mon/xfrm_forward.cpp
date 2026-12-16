/*
 * Copyright (C) 2008 The Android Open Source Project
 * Copyright (C) 2014 MediaTek Inc.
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

#define LOG_TAG "ipsec_policy_mont"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/if.h>
#include <linux/sockios.h>
#include <linux/xfrm.h>
#include <log/log.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "ifc_utils.h"
#include "ipsec_multilayer.h"
#include "netutils_wrapper_interface.h"
#include "utils.h"

#define SIOCFWDFILTER (SIOCDEVPRIVATE + 2)
#define IPV4 0x40
#define IPV6 0x60

typedef struct {
    char local_ip_c[256];
    char target_ip_s[256];
    char tunnel_ip_s[256];
    char tunnel_ip_d[256];
    char ims_ifname[IFNAMSIZ];
    short used;
    __u8 pref_s;
    __u8 pref_d;
    __u8 cnt;
    __u16 family;
} ccmni_forward_ipsec_rule_struct;

typedef struct ccmni_fwd_filter {
    __u32 action;
    __u16 ver;
    __u8 s_pref;
    __u8 d_pref;
    union {
        struct {
            __u32 saddr;
            __u32 daddr;
        } ipv4;
        struct {
            __u32 saddr[4];
            __u32 daddr[4];
        } ipv6;
    } ip;
} ccmni_fwd_filter_t;

enum CCMNI_ACTION {
    CCMNI_FLT_ADD = 1,
    CCMNI_FLT_DEL,
    CCMNI_FLT_FLUSH,
};

ccmni_forward_ipsec_rule_struct ForwardRule[RECORD_COUNT] = {};

static int isIfaceName(const char* name) {
    size_t name_len = strlen(name);
    if ((name_len == 0) || (name_len > IFNAMSIZ)) {
        return 0;
    }
    if (!isalnum(static_cast<unsigned char>(name[0]))) {
        return 0;
    }
    for (size_t i = 1; i < name_len; i++) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        if (!isalnum(c) && (c != '_') && (c != '-') && (c != ':')) {
            return 0;
        }
    }
    return 1;
}

static int matchifbyaddr(struct sockaddr* sock_addr_a, const char* addr_b, __u16 family) {
    if (sock_addr_a == nullptr || addr_b == nullptr) {
        return 0;
    }
    if (sock_addr_a->sa_family != family) {
        return 0;
    }

    switch (sock_addr_a->sa_family) {
        case AF_INET: {
            struct sockaddr_in* sock_addr_in_a = reinterpret_cast<struct sockaddr_in*>(sock_addr_a);
            struct in_addr sin_addr_b;
            memset(&sin_addr_b, 0, sizeof(sin_addr_b));
            inet_pton(AF_INET, addr_b, &sin_addr_b);
            return (sock_addr_in_a->sin_addr.s_addr == sin_addr_b.s_addr) ? 1 : 0;
        }
        case AF_INET6: {
            struct sockaddr_in6* sock_addr_in6_a =
                    reinterpret_cast<struct sockaddr_in6*>(sock_addr_a);
            struct in6_addr sin6_addr_b;
            memset(&sin6_addr_b, 0, sizeof(sin6_addr_b));
            inet_pton(AF_INET6, addr_b, &sin6_addr_b);
            return (memcmp(&sock_addr_in6_a->sin6_addr, &sin6_addr_b, sizeof(in6_addr)) == 0) ? 1
                                                                                              : 0;
        }
        default:
            return 0;
    }
}

int getifbyaddr(char* ifname, char* addr, __u8 prefix_len, __u16 family) {
    constexpr __u8 IPV4_PREFIX_LEN = 32;
    constexpr __u8 IPV6_PREFIX_LEN = 128;

    if ((family == AF_INET && prefix_len == IPV4_PREFIX_LEN) ||
        (family == AF_INET6 && prefix_len == IPV6_PREFIX_LEN)) {
        for (int i = 0; i < RECORD_COUNT; i++) {
            ccmni_forward_ipsec_rule_struct* tmp = ForwardRule + i;
            if (!strcmp(tmp->local_ip_c, addr)) {
                strlcpy(ifname, tmp->ims_ifname, IFNAMSIZ);
                return 1;
            }
        }
        struct ifaddrs* ifa_list = nullptr;
        if (getifaddrs(&ifa_list) < 0) {
            ALOGE("getifaddrs failed(%s), ifname will be hard code as ccmni4\n", strerror(errno));
            return 0;
        }
        for (struct ifaddrs* ifa_iter = ifa_list; ifa_iter; ifa_iter = ifa_iter->ifa_next) {
            if (matchifbyaddr(ifa_iter->ifa_addr, addr, family)) {
                strlcpy(ifname, ifa_iter->ifa_name, IFNAMSIZ);
                ALOGD("getifbyaddr, ifname %s\n", ifname);
                freeifaddrs(ifa_list);
                return 1;
            }
        }
        freeifaddrs(ifa_list);
        ALOGE("matchifbyaddr failed\n");
        return 0;
    } else {
        ALOGE("family %u, prefix_len %u is not valid\n", family, prefix_len);
        return 0;
    }
}

static void ifr_config(const char* src, __u8 pref_s, const char* dst, __u8 pref_d, __u16 family,
                       const char* interface, struct ifreq* ifr) {
    ccmni_fwd_filter_t* filter = reinterpret_cast<ccmni_fwd_filter_t*>(ifr->ifr_ifru.ifru_data);
    strlcpy(ifr->ifr_name, interface, IFNAMSIZ);
    filter->s_pref = pref_s;
    filter->d_pref = pref_d;
    switch (family) {
        case AF_INET:
            filter->ver = IPV4;
            rt_addr_aton(family, src, &filter->ip.ipv4.saddr);
            rt_addr_aton(family, dst, &filter->ip.ipv4.daddr);
            break;
        case AF_INET6:
            filter->ver = IPV6;
            rt_addr_aton(family, src, filter->ip.ipv6.saddr);
            rt_addr_aton(family, dst, filter->ip.ipv6.daddr);
            break;
        default:
            ALOGE("ifreq config failed due to unknown family type\n");
            break;
    }
}

static int forward_rule_isold(const char* src, __u8 pref_s, const char* dst, __u8 pref_d,
                              __u16 family) {
    for (int i = 0; i < RECORD_COUNT; i++) {
        ccmni_forward_ipsec_rule_struct* tmp = ForwardRule + i;
        if (tmp->used == 0) {
            continue;
        }
        int new_rule = strncmp(tmp->local_ip_c, src, strlen(src)) ||
                       strncmp(tmp->target_ip_s, dst, strlen(dst)) || (tmp->pref_s != pref_s) ||
                       (tmp->pref_d != pref_d) || (tmp->family != family);
        if (!new_rule) {
            return i;
        }
    }
    return -1;
}

static void forward_rule_add_old(int i, const char* tunnel_src, const char* tunnel_dst) {
    ccmni_forward_ipsec_rule_struct* tmp = ForwardRule + i;
    int ismobike = strncmp(tunnel_src, tmp->tunnel_ip_s, strlen(tunnel_src)) ||
                   strncmp(tunnel_dst, tmp->tunnel_ip_d, strlen(tunnel_dst));
    if (ismobike) {
        strlcpy(tmp->tunnel_ip_s, tunnel_src, sizeof(tmp->tunnel_ip_s));
        strlcpy(tmp->tunnel_ip_d, tunnel_dst, sizeof(tmp->tunnel_ip_d));
        tmp->cnt = 1;
    } else {
        ++tmp->cnt;
    }
}

static int forward_rule_del_old(int i, char* tunnel_dst, size_t tunnel_dst_size) {
    ccmni_forward_ipsec_rule_struct* tmp = ForwardRule + i;
    if (--tmp->cnt == 0) {
        strlcpy(tunnel_dst, tmp->tunnel_ip_d, tunnel_dst_size);
        memset(&ForwardRule[i], 0, sizeof(ccmni_forward_ipsec_rule_struct));
        ALOGI("forward rule is completely deleted\n");
        return 1;
    }
    ALOGI("forward rule has not been deleted actually\n");
    return 0;
}

static int forward_rule_add_new(const char* src, __u8 pref_s, const char* dst, __u8 pref_d,
                                const char* tunnel_src, const char* tunnel_dst,
                                const char* ims_ifname, __u16 family) {
    for (int i = 0; i < RECORD_COUNT; i++) {
        ccmni_forward_ipsec_rule_struct* tmp = ForwardRule + i;
        if (tmp->used == 0) {
            strlcpy(tmp->local_ip_c, src, sizeof(tmp->local_ip_c));
            strlcpy(tmp->target_ip_s, dst, sizeof(tmp->target_ip_s));
            strlcpy(tmp->tunnel_ip_s, tunnel_src, sizeof(tmp->tunnel_ip_s));
            strlcpy(tmp->tunnel_ip_d, tunnel_dst, sizeof(tmp->tunnel_ip_d));
            strlcpy(tmp->ims_ifname, ims_ifname, sizeof(tmp->ims_ifname));
            tmp->pref_s = pref_s;
            tmp->pref_d = pref_d;
            tmp->family = family;
            tmp->used = 1;
            tmp->cnt = 1;
            return i;
        }
    }

    ALOGE("forward rule has run out of memory\n");
    return -1;
}

static int forward_rule_count() {
    int cnt = 0;
    for (int i = 0; i < RECORD_COUNT; i++) {
        if (ForwardRule[i].used == 1) {
            cnt++;
        }
    }
    return cnt;
}

static int interfaceToTable = 0;
static int get_table_from_interface(const char* interface) {
    constexpr uint32_t ROUTE_TABLE_OFFSET_FROM_INDEX = 1000;
    uint32_t index = if_nametoindex(interface);
    if (index) {
        index += ROUTE_TABLE_OFFSET_FROM_INDEX;
        interfaceToTable = static_cast<int>(index);
        return static_cast<int>(index);
    }
    return interfaceToTable;
}

void reset_interface_ipforward(const char* outIface) {
    if (!isIfaceName(outIface)) {
        ALOGE("invalid interface %s\n", outIface);
        return;
    }

    for (int i = 0; i < RECORD_COUNT; i++) {
        ccmni_forward_ipsec_rule_struct* tmp = ForwardRule + i;
        if (tmp->used == 1) {
            char* nxthop = nullptr;
            char* tableId = nullptr;
            int table = get_table_from_interface(outIface);
            if (asprintf(&nxthop, "%s/%u", tmp->target_ip_s, tmp->pref_d) >= 0 &&
                asprintf(&tableId, "%u", table) >= 0 && nxthop != nullptr && tableId != nullptr) {
                IptablesInterface* handler = new IptablesInterface(
                        tmp->ims_ifname, outIface, nxthop, tableId, tmp->local_ip_c,
                        tmp->tunnel_ip_d, tmp->family, 0, IptablesAction::IPTABLES_RESET);
                (void)handler->start();
            }
            free(nxthop);
            free(tableId);
        }
    }
}

static int writeToFile(const char* filename, const char* value) {
    int fd = open(filename, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("Failed to open %s: %s", filename, strerror(errno));
        return -1;
    }

    const ssize_t len = static_cast<ssize_t>(strlen(value));
    if (write(fd, value, static_cast<size_t>(len)) != len) {
        ALOGE("Failed to write %s to %s: %s", value, filename, strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static int set_interface_ipforward(const char* inIface, const char* outIface, const char* src,
                                   const char* dst, __u8 prefLen, const char* tunnelDst,
                                   __u16 family, int status) {
    char* nxthop = nullptr;
    char* tableId = nullptr;
    char* accept_local_file = nullptr;
    int ret = 0;
    IptablesAction iptablesAction = static_cast<IptablesAction>(status);

    int table = get_table_from_interface(outIface);
    if (asprintf(&nxthop, "%s/%u", dst, prefLen) >= 0 && asprintf(&tableId, "%u", table) >= 0 &&
        nxthop != nullptr && tableId != nullptr) {
        IptablesInterface* handler =
                new IptablesInterface(inIface, outIface, nxthop, tableId, src, tunnelDst, family,
                                      forward_rule_count(), iptablesAction);
        ret |= handler->start();
    }
    if (asprintf(&accept_local_file, "/proc/sys/net/ipv4/conf/%s/accept_local", inIface) >= 0 &&
        accept_local_file != nullptr) {
        ret |= writeToFile(accept_local_file, status ? "1" : "0");
    }
    free(nxthop);
    free(tableId);
    free(accept_local_file);
    return ret;
}

static int set_interface_driver_forward(const char* src, __u8 pref_s, const char* dst, __u8 pref_d,
                                        __u16 family, const char* interface, int status) {
    struct ifreq ifr;
    ccmni_fwd_filter_t filter;

    memset(&ifr, 0, sizeof(ifr));
    memset(&filter, 0, sizeof(filter));
    ifr.ifr_ifru.ifru_data = &filter;
    ifr_config(src, pref_s, dst, pref_d, family, interface, &ifr);

    int ifc_ctl_sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (ifc_ctl_sock < 0) {
        ALOGE("ifc_ctl_sock create fail, %s\n", strerror(errno));
        return -errno;
    }
    filter.action = status ? CCMNI_FLT_ADD : CCMNI_FLT_DEL;
    if (ioctl(ifc_ctl_sock, SIOCFWDFILTER, &ifr) < 0) {
        int err = errno;
        ALOGE("driver forward ioctl %d failded, %s\n", SIOCFWDFILTER, strerror(err));
        close(ifc_ctl_sock);
        return -err;
    }
    close(ifc_ctl_sock);
    return 0;
}

int enable_interface_forward(char* src, __u8 pref_s, char* dst, __u8 pref_d, char* tunnel_src,
                             char* tunnel_dst, __u16 family, char* interface) {
    if (!isIfaceName(interface)) {
        ALOGE("set interface %s forward failed\n", interface);
        return -ENOENT;
    }

    int channel = forward_rule_isold(src, pref_s, dst, pref_d, family);
    if (channel >= 0) {
        forward_rule_add_old(channel, tunnel_src, tunnel_dst);
        return 0;
    }

    if (forward_rule_add_new(src, pref_s, dst, pref_d, tunnel_src, tunnel_dst, interface, family) ==
        -1) {
        ALOGE("add new forward record failed\n");
        return -1;
    }

    ifc_set_txq_state(interface, 0);

    if (set_interface_ipforward(interface, "wlan0", src, dst, pref_d, tunnel_dst, family,
                                IPFORWARD_ON)) {
        ALOGD("ip forward enabled failed\n");
    }
    if (set_interface_driver_forward(src, pref_s, dst, pref_d, family, interface, IPFORWARD_ON)) {
        ALOGD("enable driver forward failed\n");
    }
    return 0;
}

int disable_interface_forward(char* src, __u8 pref_s, char* dst, __u8 pref_d, __u16 family,
                              char* interface) {
    char tunnel_dst[256] = {0};

    if (!isIfaceName(interface)) {
        ALOGE("set interface %s forward failed\n", interface);
        return -ENOENT;
    }

    int channel = forward_rule_isold(src, pref_s, dst, pref_d, family);
    if (channel < 0) {
        ALOGI("forward rule did not be recorded and cannot be deleted\n");
        return 0;
    }

    if (!forward_rule_del_old(channel, tunnel_dst, sizeof(tunnel_dst))) {
        return 0;
    }

    if (set_interface_ipforward(interface, "wlan0", src, dst, pref_d, tunnel_dst, family,
                                IPFORWARD_OFF)) {
        ALOGD("ip forward disable failed\n");
    }
    if (set_interface_driver_forward(src, pref_s, dst, pref_d, family, interface, IPFORWARD_OFF)) {
        ALOGD("disable driver forward failed\n");
    }
    return 0;
}
