/*
 * Copyright (C) 2014 MediaTek Inc.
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

#define LOG_TAG "ipsec_policy_mont"

#include "netutils_wrapper_interface.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/fib_rules.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <log/log.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <list>
#include <map>
#include <string>
#include <vector>

#include "fork_exec_wrap.h"
#include "ifc_utils.h"
#include "utils.h"

static const char* const IPTABLES_PATH = "/system/bin/iptables-wrapper-1.0";
static const char* const IP6TABLES_PATH = "/system/bin/ip6tables-wrapper-1.0";
static const char* const NDC_PATH = "/system/bin/ndc-wrapper-1.0";

static std::map<std::string, uint32_t> gInterfaceToTable;

constexpr uint16_t U16_RTA_LENGTH(uint16_t x) {
    return RTA_LENGTH(x);
}

static const uint8_t PADDING_BUFFER[RTA_ALIGNTO] = {0, 0, 0, 0};

static const char* actionName(uint16_t action) {
    static const char* const ops[4] = {"adding", "deleting", "getting", "???"};
    return ops[action % 4];
}

static int execCommand_xfrm(int argc, const char* argv[], bool silent_xfrm) {
    int status_xfrm = 0;
    int res_xfrm = android_fork_execvp_ext(argc, const_cast<char**>(argv), &status_xfrm, false,
                                           LOG_ALOG, !silent_xfrm, nullptr, nullptr, 0);
    if (res_xfrm || !WIFEXITED(status_xfrm) || WEXITSTATUS(status_xfrm)) {
        if (res_xfrm) {
            return res_xfrm;
        }
        if (!WIFEXITED(status_xfrm)) {
            return ECHILD;
        }
    }
    return res_xfrm;
}

static int execIptables_xfrm(IptablesTarget target, bool silent_xfrm, va_list args) {
    std::list<const char*> argsList;
    argsList.push_back(nullptr);
    argsList.push_back("-w");

    const char* arg = nullptr;
    do {
        arg = va_arg(args, const char*);
        argsList.push_back(arg);
    } while (arg != nullptr);

    std::vector<const char*> argv(argsList.begin(), argsList.end());
    int argc = static_cast<int>(argv.size()) - 1;

    int res_xfrm = 0;
    if (target == V4 || target == V4V6) {
        argv[0] = IPTABLES_PATH;
        res_xfrm |= execCommand_xfrm(argc, argv.data(), silent_xfrm);
    }
    if (target == V6 || target == V4V6) {
        argv[0] = IP6TABLES_PATH;
        res_xfrm |= execCommand_xfrm(argc, argv.data(), silent_xfrm);
    }
    return res_xfrm;
}

int execIptables(int target, ...) {
    va_list args;
    va_start(args, target);
    int res = execIptables_xfrm(static_cast<IptablesTarget>(target), false, args);
    va_end(args);
    return res;
}

static int execNdcCmd_va(const char* command_xfrm, bool silent_xfrm, va_list args) {
    std::list<const char*> argsList;
    argsList.push_back(nullptr);
    argsList.push_back(command_xfrm);

    const char* arg = nullptr;
    do {
        arg = va_arg(args, const char*);
        argsList.push_back(arg);
    } while (arg != nullptr);

    std::vector<const char*> argv(argsList.begin(), argsList.end());
    int argc = static_cast<int>(argv.size()) - 1;

    std::string debug;
    for (size_t i = 1; i < argv.size() && argv[i] != nullptr; ++i) {
        debug += argv[i];
        debug += " ";
    }
    ALOGI("execNdcCmd %s\n", debug.c_str());

    argv[0] = NDC_PATH;
    return execCommand_xfrm(argc, argv.data(), silent_xfrm);
}

int execNdcCmd(const char* command, ...) {
    va_list args;
    va_start(args, command);
    int res = execNdcCmd_va(command, false, args);
    va_end(args);
    return res;
}

uint32_t getRouteTableForInterface(const char* interface) {
    constexpr uint32_t ROUTE_TABLE_OFFSET_FROM_INDEX = 1000;
    auto iter = gInterfaceToTable.find(interface);
    if (iter != gInterfaceToTable.end()) {
        return iter->second;
    }

    uint32_t index = if_nametoindex(interface);
    if (index == 0) {
        ALOGE("cannot find interface %s", interface);
        return RT_TABLE_UNSPEC;
    }
    index += ROUTE_TABLE_OFFSET_FROM_INDEX;
    gInterfaceToTable[interface] = index;
    return index;
}

void removeInterfaceFromTable(const char* interface) {
    gInterfaceToTable.erase(interface);
}

static int XfrmPrefixParse(uint8_t* family, const char* prefix, void* address,
                           uint8_t* prefixlen) {
    if (!family || !prefix || !address || !prefixlen) {
        return -EFAULT;
    }

    const char* slash = strchr(prefix, '/');
    if (!slash || !*(slash + 1)) {
        ALOGE("slash == NULL or prefixlenString == NULL");
        return -EINVAL;
    }

    char* endptr = nullptr;
    unsigned long templen = strtoul(slash + 1, &endptr, 10);
    if (*endptr != '\0' || templen > 128) {
        return -EINVAL;
    }
    *prefixlen = static_cast<uint8_t>(templen);

    bool is_v6 = (strchr(prefix, ':') != nullptr);
    *family = is_v6 ? AF_INET6 : AF_INET;
    size_t max_addr_str = is_v6 ? INET6_ADDRSTRLEN : INET_ADDRSTRLEN;
    int raw_len = is_v6 ? 16 : 4;

    if ((!is_v6 && *prefixlen > 32) || (is_v6 && *prefixlen > 128)) {
        return -EINVAL;
    }

    size_t addr_str_len = static_cast<size_t>(slash - prefix);
    if (addr_str_len >= max_addr_str) {
        return -EINVAL;
    }

    char addr_buf[INET6_ADDRSTRLEN] = {0};
    memcpy(addr_buf, prefix, addr_str_len);

    if (inet_pton(*family, addr_buf, address) < 1) {
        return -EINVAL;
    }
    return raw_len;
}

static int sendNetlinkRequest(uint16_t action, uint16_t flags, struct iovec* iov, int iovlen) {
    struct nlmsghdr nlmsg;
    memset(&nlmsg, 0, sizeof(nlmsg));
    nlmsg.nlmsg_type = action;
    nlmsg.nlmsg_flags = flags;

    iov[0].iov_base = &nlmsg;
    iov[0].iov_len = sizeof(nlmsg);
    for (int i = 0; i < iovlen; ++i) {
        nlmsg.nlmsg_len += static_cast<uint32_t>(iov[i].iov_len);
    }

    int sock = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (sock == -1) {
        return -errno;
    }

    struct sockaddr_nl kernel_nladdr;
    memset(&kernel_nladdr, 0, sizeof(kernel_nladdr));
    kernel_nladdr.nl_family = AF_NETLINK;

    if (connect(sock, reinterpret_cast<const struct sockaddr*>(&kernel_nladdr),
                sizeof(kernel_nladdr)) == -1) {
        int err = errno;
        close(sock);
        return -err;
    }

    int ret = 0;
    if (writev(sock, iov, iovlen) == -1) {
        ret = -errno;
        ALOGE("netlink socket connect/writev failed (%s)", strerror(-ret));
        close(sock);
        return ret;
    }

    if (flags & NLM_F_ACK) {
        struct {
            struct nlmsghdr msg;
            struct nlmsgerr err;
        } response;
        memset(&response, 0, sizeof(response));

        ssize_t rlen = recvfrom(sock, &response, sizeof(response), 0, nullptr, nullptr);
        if (rlen == -1) {
            ret = -errno;
            ALOGE("netlink recv failed (%s)", strerror(-ret));
        } else if (static_cast<size_t>(rlen) != sizeof(response)) {
            ALOGE("netlink ack message size error (%d != %zu)", static_cast<int>(rlen),
                  sizeof(response));
            ret = -EBADMSG;
        } else {
            ret = response.err.error;
        }
    }

    close(sock);
    return ret;
}

static int modifyIpRoute(uint16_t action, uint32_t table, const char* interface,
                         const char* destination) {
    if (!destination) {
        ALOGE("dstip is null");
        return -EFAULT;
    }

    uint8_t rawAddress[sizeof(in6_addr)] = {0};
    uint8_t family = 0;
    uint8_t prefixLength = 0;
    int rawLength = XfrmPrefixParse(&family, destination, rawAddress, &prefixLength);
    if (rawLength < 0) {
        return rawLength;
    }

    uint32_t ifindex = 0;
    if (interface != nullptr) {
        ifindex = if_nametoindex(interface);
        if (!ifindex) {
            ALOGE("if_nametoindex fail: %s", interface);
            return -ENODEV;
        }
    }

    struct rtmsg route;
    memset(&route, 0, sizeof(route));
    route.rtm_family = family;
    route.rtm_dst_len = prefixLength;
    route.rtm_protocol = RTPROT_STATIC;
    route.rtm_scope = RT_SCOPE_LINK;
    route.rtm_type = RTN_UNICAST;

    struct rtattr rtaTable = {U16_RTA_LENGTH(sizeof(uint32_t)), RTA_TABLE};
    struct rtattr rtaDst = {U16_RTA_LENGTH(static_cast<uint16_t>(rawLength)), RTA_DST};
    struct rtattr rtaOif = {U16_RTA_LENGTH(sizeof(uint32_t)), RTA_OIF};

    struct iovec iov[] = {
            {nullptr, 0},
            {&route, sizeof(route)},
            {&rtaTable, sizeof(rtaTable)},
            {&table, sizeof(table)},
            {&rtaDst, sizeof(rtaDst)},
            {rawAddress, static_cast<size_t>(rawLength)},
            {&rtaOif, interface != nullptr ? sizeof(rtaOif) : 0},
            {&ifindex, interface != nullptr ? sizeof(ifindex) : 0},
    };

    uint16_t flags = (action == RTM_NEWROUTE)
                             ? (NLM_F_REQUEST | NLM_F_ACK | NLM_F_EXCL | NLM_F_CREATE)
                             : (NLM_F_REQUEST | NLM_F_ACK);
    return sendNetlinkRequest(action, flags, iov, static_cast<int>(sizeof(iov) / sizeof(iov[0])));
}

static int modifyIpRule(int family, uint16_t action, uint32_t priority, uint8_t ruleType,
                        uint32_t table, uint32_t fwmark, uint32_t mask, const char* iif,
                        const char* dstIp) {
    if (fwmark & ~mask) {
        ALOGE("mask 0x%x does not select all the bits set in fwMark 0x%x", mask, fwmark);
        return -ERANGE;
    }

    char iifName[IFNAMSIZ] = {0};
    size_t iifLength = 0;
    size_t iifPad = 0;
    if (iif != nullptr) {
        iifLength = strlcpy(iifName, iif, IFNAMSIZ) + 1;
        if (iifLength > IFNAMSIZ) {
            ALOGE("interface name (%s) too long (%zu > %u)", iif, iifLength, IFNAMSIZ);
            return -ENAMETOOLONG;
        }
        iifPad = RTA_SPACE(iifLength) - RTA_LENGTH(iifLength);
    }

    if (!dstIp) {
        ALOGE("dstIp is null");
        return -EFAULT;
    }

    uint8_t rawAddress[sizeof(in6_addr)] = {0};
    uint8_t addrFamily = 0;
    uint8_t prefixLength = 0;
    int rawLength = XfrmPrefixParse(&addrFamily, dstIp, rawAddress, &prefixLength);
    if (rawLength < 0) {
        return rawLength;
    }
    if (addrFamily != static_cast<uint8_t>(family)) {
        ALOGE("XfrmPrefixParse fail, addrFamily(%d), family(%d)", addrFamily, family);
        return -EAFNOSUPPORT;
    }
    if (table == RT_TABLE_UNSPEC) {
        ALOGE("RT_TABLE_UNSPEC Not allowed");
        return -ENOTUNIQ;
    }

    struct fib_rule_hdr rule;
    memset(&rule, 0, sizeof(rule));
    rule.family = static_cast<uint8_t>(family);
    rule.dst_len = prefixLength;
    rule.action = ruleType;

    struct rtattr fraPriority = {U16_RTA_LENGTH(sizeof(uint32_t)), FRA_PRIORITY};
    struct rtattr fraTable = {U16_RTA_LENGTH(sizeof(uint32_t)), FRA_TABLE};
    struct rtattr fraFwmark = {U16_RTA_LENGTH(sizeof(uint32_t)), FRA_FWMARK};
    struct rtattr fraFwmask = {U16_RTA_LENGTH(sizeof(uint32_t)), FRA_FWMASK};
    struct rtattr fraDst = {U16_RTA_LENGTH(static_cast<uint16_t>(rawLength)), FRA_DST};
    struct rtattr fraIifName = {U16_RTA_LENGTH(static_cast<uint16_t>(iifLength)), FRA_IIFNAME};

    struct iovec iov[] = {
            {nullptr, 0},
            {&rule, sizeof(rule)},
            {&fraPriority, sizeof(fraPriority)},
            {&priority, sizeof(priority)},
            {&fraTable, sizeof(fraTable)},
            {&table, sizeof(table)},
            {&fraFwmark, sizeof(fraFwmark)},
            {&fwmark, sizeof(fwmark)},
            {&fraFwmask, sizeof(fraFwmask)},
            {&mask, sizeof(mask)},
            {&fraDst, sizeof(fraDst)},
            {rawAddress, static_cast<size_t>(rawLength)},
            {&fraIifName, iif != nullptr ? sizeof(fraIifName) : 0},
            {iifName, iif != nullptr ? iifLength : 0},
            {const_cast<uint8_t*>(PADDING_BUFFER), iif != nullptr ? iifPad : 0},
    };

    uint16_t flags = (action == RTM_NEWRULE) ? (NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE)
                                             : (NLM_F_REQUEST | NLM_F_ACK);
    int ret = sendNetlinkRequest(action, flags, iov, static_cast<int>(sizeof(iov) / sizeof(iov[0])));
    if (ret != 0) {
        ALOGE("Error %s %d rule: %s(%s -> %.4s lookup table %u)", actionName(action), family,
              strerror(-ret), iif ? iif : "", dstIp, table);
    } else {
        ALOGI("Success %s rule %s -> %.4s lookup table %u", actionName(action), iif ? iif : "",
              dstIp, table);
    }
    return ret;
}

const char* IptablesInterface::LOCAL_MANGLE_PREROUTING = "PREROUTING";
const char* IptablesInterface::LOCAL_FILTER_FORWARD = "oem_fwd";
const char* IptablesInterface::LOCAL_HAPPY_BOX = "bw_happy_box";

int IptablesInterface::start() {
    pthread_t thread;
    if (pthread_create(&thread, nullptr, IptablesInterface::threadStart, this)) {
        ALOGE("pthread create failed(%s)", strerror(errno));
        ifc_set_txq_state(mInIface.c_str(), 1);
        return -1;
    }
    pthread_detach(thread);
    return 0;
}

IptablesInterface::IptablesInterface(const char* inIface, const char* outIface, const char* nxthop,
                                     const char* tableId, const char* IMSinterfaceIP,
                                     const char* epdgTunnel, int family, int refCnt,
                                     IptablesAction action)
    : mInIface(inIface),
      mOutIface(outIface),
      mNxthop(nxthop),
      mTableId(tableId),
      mIMSinterfaceIP(IMSinterfaceIP),
      mEpdgTunnel(epdgTunnel),
      mFamily(family),
      mRefCnt(refCnt),
      mAction(action) {}

IptablesInterface::~IptablesInterface() {}

void* IptablesInterface::threadStart(void* obj) {
    IptablesInterface* handler = reinterpret_cast<IptablesInterface*>(obj);
    handler->run();
    delete handler;
    pthread_exit(nullptr);
    return nullptr;
}

void IptablesInterface::run() {
    switch (mAction) {
        case IptablesAction::IPTABLES_ON:
            if (enableIptables()) {
                ALOGE("enable iptables failed from %s to %s\n", mInIface.c_str(),
                      mOutIface.c_str());
            } else {
                ALOGI("enable iptables successfully from %s to %s\n", mInIface.c_str(),
                      mOutIface.c_str());
            }
            break;
        case IptablesAction::IPTABLES_OFF:
            if (disableIptables()) {
                ALOGE("disable iptables failed from %s to %s\n", mInIface.c_str(),
                      mOutIface.c_str());
            } else {
                ALOGE("disable iptables successfully from %s to %s\n", mInIface.c_str(),
                      mOutIface.c_str());
            }
            break;
        case IptablesAction::IPTABLES_RESET:
            if (disableIptables() || enableIptables()) {
                ALOGE("reset iptables failed from %s to %s\n", mInIface.c_str(),
                      mOutIface.c_str());
            } else {
                ALOGE("reset iptables successfully from %s to %s\n", mInIface.c_str(),
                      mOutIface.c_str());
            }
            break;
        default:
            break;
    }
}

int IptablesInterface::enableIptables() {
    constexpr uint32_t RULE_PRIORITY_IMS_FORWARD = 31000;
    const char* FORWARD_MARK = "0x10000";
    int res = 0;

    uint32_t table = getRouteTableForInterface(mOutIface.c_str());
    if (table == RT_TABLE_UNSPEC) {
        ALOGE("enableIptables: table == RT_TABLE_UNSPEC");
        return -ESRCH;
    }

    res |= execNdcCmd("ipfwd", "enable", mInIface.c_str(), nullptr);
    res |= modifyIpRule(mFamily, RTM_NEWRULE, RULE_PRIORITY_IMS_FORWARD, FR_ACT_TO_TBL, table, 0,
                        0xffff, mInIface.c_str(), mNxthop.c_str());
    res |= modifyIpRoute(RTM_NEWROUTE, table, mOutIface.c_str(), mNxthop.c_str());

    res |= execIptables(V4V6, "-t", "mangle", "-I", LOCAL_MANGLE_PREROUTING, "-i", mInIface.c_str(),
                        "-j", "MARK", "--set-mark", FORWARD_MARK, nullptr);
    res |= execIptables(V4V6, "-t", "filter", "-I", LOCAL_FILTER_FORWARD, "-i", mInIface.c_str(),
                        "-o", mOutIface.c_str(), "-j", "ACCEPT", nullptr);

    ifc_set_txq_state(mInIface.c_str(), 1);

    res |= execIptables(strchr(mIMSinterfaceIP.c_str(), ':') ? V6 : V4, "-t", "filter", "-I",
                        LOCAL_HAPPY_BOX, "-o", mOutIface.c_str(), "-s", mIMSinterfaceIP.c_str(),
                        "-j", "RETURN", nullptr);
    res |= execIptables(strchr(mEpdgTunnel.c_str(), ':') ? V6 : V4, "-t", "filter", "-I",
                        LOCAL_HAPPY_BOX, "-o", mOutIface.c_str(), "-d", mEpdgTunnel.c_str(), "-j",
                        "RETURN", nullptr);
    res |= execIptables(strchr(mIMSinterfaceIP.c_str(), ':') ? V6 : V4, "-t", "filter", "-I",
                        LOCAL_HAPPY_BOX, "-i", mOutIface.c_str(), "-d", mIMSinterfaceIP.c_str(),
                        "-j", "RETURN", nullptr);
    res |= execIptables(strchr(mEpdgTunnel.c_str(), ':') ? V6 : V4, "-t", "filter", "-I",
                        LOCAL_HAPPY_BOX, "-i", mOutIface.c_str(), "-s", mEpdgTunnel.c_str(), "-j",
                        "RETURN", nullptr);
    return res;
}

int IptablesInterface::disableIptables() {
    constexpr uint32_t RULE_PRIORITY_IMS_FORWARD = 31000;
    const char* FORWARD_MARK = "0x10000";
    int res = 0;

    uint32_t table = getRouteTableForInterface(mOutIface.c_str());
    if (table == RT_TABLE_UNSPEC) {
        ALOGE("enableIptables: table == RT_TABLE_UNSPEC");
        res = -ESRCH;
    }

    removeInterfaceFromTable(mOutIface.c_str());

    res |= execNdcCmd("ipfwd", "disable", mInIface.c_str(), nullptr);
    res |= execIptables(V4V6, "-t", "mangle", "-D", LOCAL_MANGLE_PREROUTING, "-i", mInIface.c_str(),
                        "-j", "MARK", "--set-mark", FORWARD_MARK, nullptr);
    res |= execIptables(V4V6, "-t", "filter", "-D", LOCAL_FILTER_FORWARD, "-i", mInIface.c_str(),
                        "-o", mOutIface.c_str(), "-j", "ACCEPT", nullptr);
    res |= execIptables(strchr(mIMSinterfaceIP.c_str(), ':') ? V6 : V4, "-t", "filter", "-D",
                        LOCAL_HAPPY_BOX, "-o", mOutIface.c_str(), "-s", mIMSinterfaceIP.c_str(),
                        "-j", "RETURN", nullptr);
    res |= execIptables(strchr(mEpdgTunnel.c_str(), ':') ? V6 : V4, "-t", "filter", "-D",
                        LOCAL_HAPPY_BOX, "-o", mOutIface.c_str(), "-d", mEpdgTunnel.c_str(), "-j",
                        "RETURN", nullptr);
    res |= execIptables(strchr(mIMSinterfaceIP.c_str(), ':') ? V6 : V4, "-t", "filter", "-D",
                        LOCAL_HAPPY_BOX, "-i", mOutIface.c_str(), "-d", mIMSinterfaceIP.c_str(),
                        "-j", "RETURN", nullptr);
    res |= execIptables(strchr(mEpdgTunnel.c_str(), ':') ? V6 : V4, "-t", "filter", "-D",
                        LOCAL_HAPPY_BOX, "-i", mOutIface.c_str(), "-s", mEpdgTunnel.c_str(), "-j",
                        "RETURN", nullptr);

    if (mRefCnt == 0) {
        res |= modifyIpRule(mFamily, RTM_DELRULE, RULE_PRIORITY_IMS_FORWARD, FR_ACT_TO_TBL, table,
                            0, 0xffff, mInIface.c_str(), mNxthop.c_str());
        res |= modifyIpRoute(RTM_DELROUTE, table, mOutIface.c_str(), mNxthop.c_str());
    }
    return res;
}
