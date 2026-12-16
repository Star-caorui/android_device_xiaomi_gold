/*
 * Copyright (C) 2004 USAGI/WIDE Project
 * Copyright (C) 2014 MediaTek Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#define LOG_TAG "ipsec_policy_mont"

#include <arpa/inet.h>
#include <cutils/properties.h>
#include <endian.h>
#include <errno.h>
#include <linux/if.h>
#include <linux/if_link.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/ipsec.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/xfrm.h>
#include <log/log.h>
#include <net/if.h>
#include <netdb.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "ipsec_multilayer.h"
#include "utils.h"

struct rtnl_handle rth = {-1, {0, 0, 0, 0}, {0, 0, 0, 0}, 0, 0};
struct rtnl_handle rth_link = {-1, {0, 0, 0, 0}, {0, 0, 0, 0}, 0, 0};
int record_only = 1;

int parse_rtattr(struct rtattr* tb[], int max, struct rtattr* rta, int len) {
    memset(tb, 0, sizeof(struct rtattr*) * (max + 1));
    while (RTA_OK(rta, len)) {
        if ((rta->rta_type <= max) && (!tb[rta->rta_type])) {
            tb[rta->rta_type] = rta;
        }
        rta = RTA_NEXT(rta, len);
    }
    if (len) {
        fprintf(stderr, "!!!Deficit %d, rta_len=%d\n", len, rta->rta_len);
    }
    return 0;
}

static inline __u32 nl_mgrp(__u32 group) {
    if (group > 31) {
        ALOGD("Use setsockopt for this group %d\n", group);
        return static_cast<__u32>(-1);
    }
    return group ? (1U << (group - 1)) : 0;
}

int rtnl_wilddump_request(struct rtnl_handle* rth_h, int family, int type) {
    struct {
        struct nlmsghdr nlh;
        struct rtgenmsg g;
        __u16 align_rta;
        struct rtattr ext_req;
        __u32 ext_filter_mask;
    } req;

    memset(&req, 0, sizeof(req));
    req.nlh.nlmsg_len = sizeof(req);
    req.nlh.nlmsg_type = static_cast<__u16>(type);
    req.nlh.nlmsg_flags = NLM_F_DUMP | NLM_F_REQUEST;
    req.nlh.nlmsg_pid = static_cast<__u32>(getpid());
    req.nlh.nlmsg_seq = rth_h->dump = ++rth_h->seq;
    req.g.rtgen_family = static_cast<unsigned char>(family);

    req.ext_req.rta_type = IFLA_EXT_MASK;
    req.ext_req.rta_len = RTA_LENGTH(sizeof(__u32));
    req.ext_filter_mask = RTEXT_FILTER_VF;

    return static_cast<int>(send(rth_h->fd, &req, sizeof(req), 0));
}

void rtnl_close(struct rtnl_handle* rth_h) {
    if (rth_h->fd >= 0) {
        close(rth_h->fd);
        rth_h->fd = -1;
    }
}

int rtnl_open_byproto(struct rtnl_handle* rth_h, unsigned subscriptions, int protocol) {
    memset(rth_h, 0, sizeof(*rth_h));

    rth_h->fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, protocol);
    if (rth_h->fd < 0) {
        ALOGE("Cannot open netlink socket,errno:%d\n", errno);
        return -1;
    }

    memset(&rth_h->local, 0, sizeof(rth_h->local));
    rth_h->local.nl_family = AF_NETLINK;
    rth_h->local.nl_groups = subscriptions;

    if (bind(rth_h->fd, reinterpret_cast<struct sockaddr*>(&rth_h->local),
             sizeof(rth_h->local)) < 0) {
        ALOGE("Cannot bind netlink socket\n");
        close(rth_h->fd);
        rth_h->fd = -1;
        return -1;
    }
    return 0;
}

int rtnl_listen(struct rtnl_handle* rtnl, rtnl_filter_t handler) {
    int status;
    struct nlmsghdr* h;
    struct sockaddr_nl nladdr;
    struct iovec iov;
    struct msghdr msg;
    char buf[16384];

    memset(&msg, 0, sizeof(msg));
    msg.msg_name = &nladdr;
    msg.msg_namelen = sizeof(nladdr);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    memset(&nladdr, 0, sizeof(nladdr));
    nladdr.nl_family = AF_NETLINK;
    iov.iov_base = buf;

    while (1) {
        iov.iov_len = sizeof(buf);
        status = static_cast<int>(recvmsg(rtnl->fd, &msg, 0));

        if (status < 0) {
            if (errno == EINTR || errno == EAGAIN) {
                continue;
            }
            ALOGD("netlink receive error %s (%d)\n", strerror(errno), errno);
            if (errno == ENOBUFS) {
                continue;
            }
            return -1;
        }
        if (status == 0) {
            ALOGE("EOF on netlink\n");
            return -1;
        }
        if (msg.msg_namelen != sizeof(nladdr)) {
            ALOGE("Sender address length == %d\n", msg.msg_namelen);
            return -1;
        }
        for (h = reinterpret_cast<struct nlmsghdr*>(buf);
             status >= static_cast<int>(sizeof(*h));) {
            int err;
            int len = static_cast<int>(h->nlmsg_len);
            int l = len - static_cast<int>(sizeof(*h));

            if (l < 0 || len > status) {
                if (msg.msg_flags & MSG_TRUNC) {
                    ALOGE("Truncated message\n");
                    return -1;
                }
                ALOGE("!!!malformed message: len=%d\n", len);
                return -1;
            }
            if (h->nlmsg_pid != static_cast<unsigned int>(getpid())) {
                record_only = 0;
            } else {
                record_only = 1;
            }
            err = handler(h);
            if (err < 0) {
                return err;
            }

            status -= NLMSG_ALIGN(len);
            h = reinterpret_cast<struct nlmsghdr*>(reinterpret_cast<char*>(h) + NLMSG_ALIGN(len));
        }
        if (msg.msg_flags & MSG_TRUNC) {
            ALOGD("Message truncated\n");
            continue;
        }
        if (status) {
            ALOGE("!!!Remnant of size %d\n", status);
            return -1;
        }
        return status;
    }
}

int rtnl_talk(struct rtnl_handle* rtnl, struct nlmsghdr* n, unsigned groups,
              struct nlmsghdr* answer) {
    struct sockaddr_nl nladdr;
    struct iovec iov = {
            .iov_base = reinterpret_cast<void*>(n),
            .iov_len = n->nlmsg_len,
    };
    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_name = &nladdr;
    msg.msg_namelen = sizeof(nladdr);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    memset(&nladdr, 0, sizeof(nladdr));
    nladdr.nl_family = AF_NETLINK;
    nladdr.nl_pid = static_cast<__u32>(getpid());
    nladdr.nl_groups = groups;

    n->nlmsg_seq = ++rtnl->seq;
    if (answer == nullptr) {
        n->nlmsg_flags |= NLM_F_ACK;
    }

    ssize_t status = sendmsg(rtnl->fd, &msg, 0);
    if (status < 0) {
        ALOGD("Cannot talk to rtnetlink");
        return -1;
    }
    return 0;
}

static int check_netlink_length(const struct nlmsghdr* nh, size_t size) {
    if (nh->nlmsg_len < NLMSG_LENGTH(size)) {
        return 0;
    }
    return 1;
}

static void link_state_process(const struct nlmsghdr* nh) {
    constexpr int LINKDOWN = 0;
    constexpr int LINKUP = 1;
    int current_status;
    static int last_status = LINKDOWN;
    static int route_ready = 0;
    int type = nh->nlmsg_type;

    switch (type) {
        case RTM_NEWLINK:
        case RTM_DELLINK: {
            const struct ifinfomsg* ifi =
                    reinterpret_cast<const struct ifinfomsg*>(NLMSG_DATA(nh));
            if (!check_netlink_length(nh, sizeof(*ifi))) {
                break;
            }
            if ((ifi->ifi_flags & IFF_LOOPBACK) != 0) {
                break;
            }
            size_t len = IFLA_PAYLOAD(nh);
            struct rtattr* rta;
            for (rta = IFLA_RTA(ifi); RTA_OK(rta, len); rta = RTA_NEXT(rta, len)) {
                if (rta->rta_type == IFLA_IFNAME) {
                    if (!strncmp(static_cast<char*>(RTA_DATA(rta)), "wlan0", 5)) {
                        current_status = (ifi->ifi_flags & IFF_LOWER_UP) ? LINKUP : LINKDOWN;
                        if (last_status == current_status) {
                            break;
                        }
                        last_status = current_status;
                        if (current_status == LINKUP) {
                            route_ready = 1;
                        }
                        break;
                    }
                }
            }
            break;
        }
        case RTM_NEWROUTE: {
            const struct rtmsg* rtm = reinterpret_cast<const struct rtmsg*>(NLMSG_DATA(nh));
            if (!check_netlink_length(nh, sizeof(*rtm))) {
                break;
            }
            if ((rtm->rtm_protocol == RTPROT_STATIC || rtm->rtm_protocol == RTPROT_RA) &&
                route_ready) {
                size_t len = RTM_PAYLOAD(nh);
                struct rtattr* rta;
                for (rta = RTM_RTA(rtm); RTA_OK(rta, len); rta = RTA_NEXT(rta, len)) {
                    if (rta->rta_type == RTA_OIF) {
                        char dev[IFNAMSIZ] = {0};
                        if (if_indextoname(*static_cast<unsigned int*>(RTA_DATA(rta)), dev) &&
                            !strncmp(dev, "wlan0", 5)) {
                            reset_interface_ipforward("wlan0");
                            route_ready = 0;
                            break;
                        }
                    }
                }
            }
            break;
        }
    }
}

static int link_accept_msg(struct nlmsghdr* n) {
    switch (n->nlmsg_type) {
        case RTM_NEWLINK:
        case RTM_DELLINK:
        case RTM_NEWROUTE:
            link_state_process(n);
            return 0;
    }
    return 0;
}

static int xfrm_accept_msg(struct nlmsghdr* n) {
    switch (n->nlmsg_type) {
        case XFRM_MSG_NEWSA:
        case XFRM_MSG_DELSA:
        case XFRM_MSG_UPDSA:
        case XFRM_MSG_EXPIRE:
        case XFRM_MSG_FLUSHSA:
            xfrm_state_process(n);
            return 0;
        case XFRM_MSG_NEWPOLICY:
        case XFRM_MSG_DELPOLICY:
        case XFRM_MSG_UPDPOLICY:
        case XFRM_MSG_POLEXPIRE:
            xfrm_policy_process(n);
            return 0;
        case XFRM_MSG_GETPOLICY:
            xfrm_policy_record(n);
            return 0;
        case XFRM_MSG_FLUSHPOLICY:
            xfrm_policy_flush(n);
            return 0;
        case XFRM_MSG_ACQUIRE:
            xfrm_acquire_process(n);
            break;
        default:
            break;
    }
    return 0;
}

int main(void) {
    char xfrm_support[128] = {0};
    if (property_get("persist.vendor.xfrm_support", xfrm_support, "0") == 0) {
        ALOGE("get property failed,errno:%d\n", errno);
        exit(1);
    }
    if (xfrm_support[0] == '1') {
        exit(1);
    }

    int ret_send = 0;
    char version[128] = {0};
    unsigned groups = ~0U;

    pid_t tid = gettid();
    int ret_prio = setpriority(0, static_cast<id_t>(tid), -20);
    ALOGD("threaid priority %d,result:%d\n", getpriority(0, static_cast<id_t>(gettid())), ret_prio);

    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(3, &cpuset);
    sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);

    rtnl_close(&rth);
    rtnl_close(&rth_link);
    groups |= (nl_mgrp(XFRMNLGRP_ACQUIRE) | nl_mgrp(XFRMNLGRP_EXPIRE) | nl_mgrp(XFRMNLGRP_SA) |
               nl_mgrp(XFRMNLGRP_POLICY));

    if (rtnl_open_byproto(&rth, groups, NETLINK_XFRM) < 0) {
        exit(1);
    }
    if (rtnl_open_byproto(&rth_link, RTMGRP_LINK | RTMGRP_IPV4_ROUTE | RTMGRP_IPV6_ROUTE,
                          NETLINK_ROUTE) < 0) {
        exit(1);
    }

    int ret = property_set("vendor.net.ims.ipsec.version", "2.0");
    if (ret != 0) {
        ALOGE("set property failed,errno:%d\n", errno);
        exit(1);
    } else {
        property_get("vendor.net.ims.ipsec.version", version, "");
        ALOGD("getproperty-- vendor.net.ims.ipsec.version :%s\n", version);
    }

    ret_send = rtnl_wilddump_request(&rth, AF_UNSPEC, XFRM_MSG_GETPOLICY);
    if (ret_send < 0) {
        ALOGE("send error,errno:%d\n", errno);
    } else {
        ALOGD("send success to get previous policy,ret_send:%d\n", ret_send);
    }

    while (1) {
        int maxfd = -1;
        int rc = 0;
        fd_set read_fds;

        FD_ZERO(&read_fds);
        FD_SET(rth.fd, &read_fds);
        if (rth.fd > maxfd) {
            maxfd = rth.fd;
        }
        FD_SET(rth_link.fd, &read_fds);
        if (rth_link.fd > maxfd) {
            maxfd = rth_link.fd;
        }
        if ((rc = select(maxfd + 1, &read_fds, nullptr, nullptr, nullptr)) < 0) {
            if (errno == EINTR) {
                continue;
            }
            ALOGE("select failed (%s)\n", strerror(errno));
            sleep(1);
            continue;
        } else if (!rc) {
            continue;
        }
        if (FD_ISSET(rth_link.fd, &read_fds)) {
            if (rtnl_listen(&rth_link, link_accept_msg) < 0) {
                exit(2);
            }
        }
        if (FD_ISSET(rth.fd, &read_fds)) {
            if (rtnl_listen(&rth, xfrm_accept_msg) < 0) {
                exit(2);
            }
        }
    }
}
