/*
 * Copyright (C) 2004 USAGI/WIDE Project
 * Copyright (C) 2014 MediaTek Inc.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __IPSEC_MON_UTILS_H__
#define __IPSEC_MON_UTILS_H__

#include <arpa/inet.h>
#include <asm/types.h>
#include <linux/if_addr.h>
#include <linux/if_link.h>
#include <linux/neighbour.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/xfrm.h>
#include <stdlib.h>
#include <string.h>

#define NLMSG_BUF_SIZE 4096
#define RTA_BUF_SIZE 2048
#define XFRM_TMPLS_BUF_SIZE 1024

#ifndef NLMSG_TAIL
#define NLMSG_TAIL(nmsg) \
    ((struct rtattr*)(((char*)(nmsg)) + NLMSG_ALIGN((nmsg)->nlmsg_len)))
#endif

struct rtnl_handle {
    int fd;
    struct sockaddr_nl local;
    struct sockaddr_nl peer;
    __u32 seq;
    __u32 dump;
};

struct req_handle {
    struct nlmsghdr n;
    struct xfrm_userpolicy_info xpinfo;
    char buf[RTA_BUF_SIZE];
};

typedef int (*rtnl_filter_t)(struct nlmsghdr* n);
extern int record_only;

#define XFRMS_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_usersa_info))))
#define XFRMP_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_userpolicy_info))))
#define XFRMSID_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_usersa_id))))
#define XFRMPID_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_userpolicy_id))))
#define XFRMACQ_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_user_acquire))))
#define XFRMEXP_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_user_expire))))
#define XFRMPEXP_RTA(x) \
    ((struct rtattr*)(((char*)(x)) + NLMSG_ALIGN(sizeof(struct xfrm_user_polexpire))))

void rt_addr_ntoa(int af, const void* addr, char* buf, int buflen);
void rt_addr_aton(int af, const char* srcaddr, void* dstbuf);

int rtnl_listen(struct rtnl_handle* rtnl, rtnl_filter_t handler);
int parse_rtattr(struct rtattr* tb[], int max, struct rtattr* rta, int len);
int rtnl_open_byproto(struct rtnl_handle* rth, unsigned subscriptions, int protocol);
void rtnl_close(struct rtnl_handle* rth);
int xfrm_state_process(struct nlmsghdr* n);
int xfrm_policy_flush(struct nlmsghdr* n);
int xfrm_policy_process(struct nlmsghdr* n);
int xfrm_acquire_process(struct nlmsghdr* n);
int xfrm_policy_record(struct nlmsghdr* n);
int rtnl_talk(struct rtnl_handle* rtnl, struct nlmsghdr* n, unsigned groups,
              struct nlmsghdr* answer);

int disable_interface_forward(char* src, __u8 pref_s, char* dst, __u8 pref_d, __u16 family,
                              char* interface);
int enable_interface_forward(char* src, __u8 pref_s, char* dst, __u8 pref_d, char* tunnel_src,
                             char* tunnel_dst, __u16 family, char* interface);
void reset_interface_ipforward(const char* outIface);
int getifbyaddr(char* ifname, char* addr, __u8 prefix_len, __u16 family);

#endif /* __IPSEC_MON_UTILS_H__ */
