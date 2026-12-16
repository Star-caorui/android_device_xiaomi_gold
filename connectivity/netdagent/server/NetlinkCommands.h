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

#ifndef NETD_SERVER_NETLINK_UTIL_H
#define NETD_SERVER_NETLINK_UTIL_H

#include <functional>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <stdint.h>
#include <sys/uio.h>

namespace android {
namespace netdagent {

#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))

const sockaddr_nl KERNEL_NLADDR = {AF_NETLINK, 0, 0, 0};

const uint16_t NETLINK_REQUEST_FLAGS = NLM_F_REQUEST | NLM_F_ACK;
const uint16_t NETLINK_CREATE_REQUEST_FLAGS = NETLINK_REQUEST_FLAGS | NLM_F_CREATE | NLM_F_EXCL;
const uint16_t NETLINK_DUMP_FLAGS = NLM_F_REQUEST | NLM_F_DUMP;

const int kNetlinkDumpBufferSize = 8192;
typedef std::function<void(nlmsghdr*)> NetlinkDumpCallback;
typedef std::function<bool(nlmsghdr*)> NetlinkDumpFilter;

int openNetlinkSocket(int protocol);
int recvNetlinkAck(int sock);

#ifdef __clang__
#if __has_feature(address_sanitizer)
__attribute__((optnone))
#endif
#endif
int sendNetlinkRequest(uint16_t action, uint16_t flags, iovec* iov, int iovlen,
                       const NetlinkDumpCallback* callback);

int processNetlinkDump(int sock, const NetlinkDumpCallback& callback);

int rtNetlinkFlush(uint16_t getAction, uint16_t deleteAction, const char* what,
                   const NetlinkDumpFilter& shouldDelete);

uint32_t getRtmU32Attribute(const nlmsghdr* nlh, int attribute);

}  // namespace netdagent
}  // namespace android

#endif  // NETD_SERVER_NETLINK_UTIL_H
