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
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fib_rules.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "IptablesInterface.h"
#include "NetdagentUtils.h"
#include "NetlinkCommands.h"
#include "NetworkController.h"
#define LOG_TAG "NetdagentNetwork"
#include "log/log.h"

namespace android {
namespace netdagent {

const char* const NetworkController::IIF_NONE = NULL;
const char* const NetworkController::OIF_NONE = NULL;
const bool NetworkController::ACTION_ADD = true;
const bool NetworkController::ACTION_DEL = false;

const uint32_t NetworkController::ROUTE_TABLE_LOCAL_NETWORK = 97;
const uint32_t NetworkController::ROUTE_TABLE_LEGACY_NETWORK = 98;
const uint32_t NetworkController::ROUTE_TABLE_LEGACY_SYSTEM = 99;

const char* const NetworkController::ROUTE_TABLE_NAME_LOCAL_NETWORK = "local_network";
const char* const NetworkController::ROUTE_TABLE_NAME_LEGACY_NETWORK = "legacy_network";
const char* const NetworkController::ROUTE_TABLE_NAME_LEGACY_SYSTEM = "legacy_system";

const char* const NetworkController::ROUTE_TABLE_NAME_LOCAL = "local";
const char* const NetworkController::ROUTE_TABLE_NAME_MAIN = "main";

const int NetworkController::ROUTE_TABLE_OFFSET_FROM_INDEX = 1000;

const char* NetworkController::LOCAL_FILTER_FORWARD = "oem_fwd";            // AOSP chain
const char* NetworkController::LOCAL_MANGLE_PREROUTING = "oem_mangle_pre";  // mtk new chain
const char* NetworkController::LOCAL_FILTER_OUT = "oem_out";                // AOSP chain
const char* NetworkController::LOCAL_FILTER_INPUT = "oem_input";            // mtk new chain

constexpr uint16_t U16_RTA_LENGTH(uint16_t x) {
    return RTA_LENGTH(x);
}

rtattr RTATTR_TABLE = {U16_RTA_LENGTH(sizeof(uint32_t)), RTA_TABLE};
rtattr RTATTR_OIF = {U16_RTA_LENGTH(sizeof(uint32_t)), RTA_OIF};

uint8_t PADDING_BUFFER[RTA_ALIGNTO] = {0, 0, 0, 0};

const char* actionName(uint16_t action) {
    static const char* ops[4] = {"adding", "deleting", "getting", "???"};
    return ops[action % 4];
}

const char* familyName(uint8_t family) {
    switch (family) {
        case AF_INET:
            return "IPv4";
        case AF_INET6:
            return "IPv6";
        default:
            return "???";
    }
}

static int parsePrefix(const char* prefix, uint8_t* family, void* address, int size,
                       uint8_t* prefixlen) {
    if (!prefix || !family || !address || !prefixlen) {
        return -EFAULT;
    }

    const char* slash = strchr(prefix, '/');
    if (!slash || !*(slash + 1)) return -EINVAL;
    const char* prefixlenString = slash + 1;

    char* endptr;
    unsigned long templen = strtoul(prefixlenString, &endptr, 10);
    if (*endptr || templen > 255) {
        return -EINVAL;
    }
    *prefixlen = static_cast<uint8_t>(templen);

    std::string addressString(prefix, slash - prefix);

    addrinfo* res = nullptr;
    addrinfo hints = {};
    hints.ai_flags = AI_NUMERICHOST;
    int ret = getaddrinfo(addressString.c_str(), NULL, &hints, &res);
    if (ret || !res) {
        return -EINVAL;
    }

    void* rawAddress;
    int rawLength;
    switch (res[0].ai_family) {
        case AF_INET: {
            if (*prefixlen > 32) {
                freeaddrinfo(res);
                return -EINVAL;
            }
            sockaddr_in* sin = reinterpret_cast<sockaddr_in*>(res[0].ai_addr);
            rawAddress = &sin->sin_addr;
            rawLength = 4;
            break;
        }
        case AF_INET6: {
            if (*prefixlen > 128) {
                freeaddrinfo(res);
                return -EINVAL;
            }
            sockaddr_in6* sin6 = reinterpret_cast<sockaddr_in6*>(res[0].ai_addr);
            rawAddress = &sin6->sin6_addr;
            rawLength = 16;
            break;
        }
        default: {
            freeaddrinfo(res);
            return -EAFNOSUPPORT;
        }
    }

    if (rawLength > size) {
        freeaddrinfo(res);
        return -ENOSPC;
    }

    *family = res[0].ai_family;
    memcpy(address, rawAddress, rawLength);
    freeaddrinfo(res);

    return rawLength;
}

std::map<std::string, uint32_t> interfaceToTable;
uint32_t NetworkController::getRouteTableForInterface(const char* interface) {
    uint32_t index = if_nametoindex(interface);
    if (index) {
        index += ROUTE_TABLE_OFFSET_FROM_INDEX;
        interfaceToTable[interface] = index;
        return index;
    }
    auto iter = interfaceToTable.find(interface);
    if (iter == interfaceToTable.end()) {
        ALOGE("cannot find interface %s", interface);
        return RT_TABLE_UNSPEC;
    }
    return iter->second;
}

int NetworkController::modifyIpRoute(uint16_t action, uint32_t table, const char* interface,
                                     const char* destination, const char* nexthop) {
    if (!destination) {
        ALOGE("null destination");
        return -EFAULT;
    }

    uint8_t rawAddress[sizeof(in6_addr)];
    uint8_t family;
    uint8_t prefixLength;
    int rawLength =
            parsePrefix(destination, &family, rawAddress, sizeof(rawAddress), &prefixLength);
    if (rawLength < 0) {
        ALOGE("parsePrefix failed for destination %s (%s)", destination, strerror(-rawLength));
        return rawLength;
    }

    if (static_cast<size_t>(rawLength) > sizeof(rawAddress)) {
        ALOGE("impossible! address too long (%d vs %zu)", rawLength, sizeof(rawAddress));
        return -ENOBUFS;
    }

    uint8_t type = RTN_UNICAST;
    uint32_t ifindex = 0;
    uint8_t rawNexthop[sizeof(in6_addr)];

    if (nexthop && !strcmp(nexthop, "unreachable")) {
        type = RTN_UNREACHABLE;
        interface = OIF_NONE;
        nexthop = NULL;
    } else if (nexthop && !strcmp(nexthop, "throw")) {
        type = RTN_THROW;
        interface = OIF_NONE;
        nexthop = NULL;
    } else {
        if (interface != OIF_NONE) {
            ifindex = if_nametoindex(interface);
            if (!ifindex) {
                ALOGE("cannot find interface %s", interface);
                return -ENODEV;
            }
        }

        if (nexthop && inet_pton(family, nexthop, rawNexthop) <= 0) {
            ALOGE("inet_pton failed for nexthop %s", nexthop);
            return -EINVAL;
        }
    }

    rtmsg route = {};
    route.rtm_family = family;
    route.rtm_dst_len = prefixLength;
    route.rtm_protocol = RTPROT_STATIC;
    route.rtm_scope = static_cast<uint8_t>(nexthop ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK);
    route.rtm_type = type;

    rtattr rtaDst = {U16_RTA_LENGTH(rawLength), RTA_DST};
    rtattr rtaGateway = {U16_RTA_LENGTH(rawLength), RTA_GATEWAY};

    iovec iov[] = {
            {NULL, 0},
            {&route, sizeof(route)},
            {&RTATTR_TABLE, sizeof(RTATTR_TABLE)},
            {&table, sizeof(table)},
            {&rtaDst, sizeof(rtaDst)},
            {rawAddress, static_cast<size_t>(rawLength)},
            {&RTATTR_OIF, interface != OIF_NONE ? sizeof(RTATTR_OIF) : 0},
            {&ifindex, interface != OIF_NONE ? sizeof(ifindex) : 0},
            {&rtaGateway, nexthop ? sizeof(rtaGateway) : 0},
            {rawNexthop, nexthop ? static_cast<size_t>(rawLength) : 0},
    };

    uint16_t flags =
            (action == RTM_NEWROUTE) ? NETLINK_CREATE_REQUEST_FLAGS : NETLINK_REQUEST_FLAGS;
    int ret = sendNetlinkRequest(action, flags, iov, ARRAY_SIZE(iov), nullptr);
    if (ret) {
        ALOGE("Error %s route %s -> %s %s to table %u: %s", actionName(action), destination,
              nexthop, interface, table, strerror(-ret));
    }
    return ret;
}

int NetworkController::modifyRoute(uint16_t action, const char* interface, const char* destination,
                                   const char* nexthop, TableType tableType) {
    uint32_t table = RT_TABLE_UNSPEC;
    switch (tableType) {
        case INTERFACE: {
            table = getRouteTableForInterface(interface);
            if (table == RT_TABLE_UNSPEC) {
                return -ESRCH;
            }
            break;
        }
        case LOCAL_NETWORK:
            table = ROUTE_TABLE_LOCAL_NETWORK;
            break;
        case LEGACY_NETWORK:
            table = ROUTE_TABLE_LEGACY_NETWORK;
            break;
        case LEGACY_SYSTEM:
            table = ROUTE_TABLE_LEGACY_SYSTEM;
            break;
    }

    int ret = modifyIpRoute(action, table, interface, destination, nexthop);
    if (ret && !(action == RTM_NEWROUTE && ret == -EEXIST)) {
        return ret;
    }

    return 0;
}

int NetworkController::addRoute(const char* interface, const char* destination, const char* nexthop,
                                TableType tableType) {
    return modifyRoute(RTM_NEWROUTE, interface, destination, nexthop, tableType);
}

int NetworkController::removeRoute(const char* interface, const char* destination,
                                   const char* nexthop, TableType tableType) {
    return modifyRoute(RTM_DELROUTE, interface, destination, nexthop, tableType);
}

static uint32_t getRulePriority(const nlmsghdr* nlh) {
    return getRtmU32Attribute(nlh, FRA_PRIORITY);
}

static uint32_t getRouteTable(const nlmsghdr* nlh) {
    return getRtmU32Attribute(nlh, RTA_TABLE);
}

int NetworkController::flushRules() {
    NetlinkDumpFilter shouldDelete = [](nlmsghdr* nlh) { return getRulePriority(nlh) != 0; };
    return rtNetlinkFlush(RTM_GETRULE, RTM_DELRULE, "rules", shouldDelete);
}

int NetworkController::flushRoutes(uint32_t table) {
    NetlinkDumpFilter shouldDelete = [table](nlmsghdr* nlh) { return getRouteTable(nlh) == table; };
    return rtNetlinkFlush(RTM_GETROUTE, RTM_DELROUTE, "routes", shouldDelete);
}

int NetworkController::flushRoutes(const char* interface) {
    uint32_t table = getRouteTableForInterface(interface);
    if (table == RT_TABLE_UNSPEC) {
        return -ESRCH;
    }

    int ret = flushRoutes(table);
    if (ret == 0) {
        interfaceToTable.erase(interface);
    }

    return ret;
}

int NetworkController::forwardIpsec(char* inIface, char* outIface, char* nxthop, char* tableId,
                                    int family, int enable) {
    int res = 0;
    const char* FORWARD_MARK = "0x10000";
    if (!isIfaceName(inIface) || !isIfaceName(outIface)) {
        return -1;
    }
    ALOGI("Setting IP forward enable = %d from %s to %s\n", enable, inIface, outIface);
    if (enable) {
        res |= execNdcCmd("ipfwd", "enable", "ipsec", NULL);
        res |= execIptables(V4V6, "-t", "mangle", "-I", LOCAL_MANGLE_PREROUTING, "-i", inIface,
                            "-j", "MARK", "--set-mark", FORWARD_MARK, NULL);
        res |= execIptables(V4V6, "-t", "filter", "-I", LOCAL_FILTER_FORWARD, "-i", inIface, "-o",
                            outIface, "-j", "ACCEPT", NULL);
        res |= execIptables(V4V6, "-t", "filter", "-I", LOCAL_FILTER_OUT, "-o", outIface, "-m",
                            "mark", "--mark", FORWARD_MARK, "-j", "ACCEPT", NULL);
        res |= execIptables(V4V6, "-t", "filter", "-I", LOCAL_FILTER_INPUT, "-i", outIface, "-j",
                            "ACCEPT", NULL);
        res |= execIpCmd(family, "route", "add", nxthop, "dev", outIface, "table", tableId, NULL);
    } else {
        res |= execNdcCmd("ipfwd", "disable", "ipsec", NULL);
        res |= execIptables(V4V6, "-t", "mangle", "-D", LOCAL_MANGLE_PREROUTING, "-i", inIface,
                            "-j", "MARK", "--set-mark", FORWARD_MARK, NULL);
        res |= execIptables(V4V6, "-t", "filter", "-D", LOCAL_FILTER_FORWARD, "-i", inIface, "-o",
                            outIface, "-j", "ACCEPT", NULL);
        res |= execIptables(V4V6, "-t", "filter", "-D", LOCAL_FILTER_OUT, "-o", outIface, "-m",
                            "mark", "--mark", FORWARD_MARK, "-j", "ACCEPT", NULL);
        res |= execIptables(V4V6, "-t", "filter", "-D", LOCAL_FILTER_INPUT, "-i", outIface, "-j",
                            "ACCEPT", NULL);
        res |= execIpCmd(family, "route", "del", nxthop, "dev", outIface, "table", tableId, NULL);
    }
    return res;
}

}  // namespace netdagent
}  // namespace android
