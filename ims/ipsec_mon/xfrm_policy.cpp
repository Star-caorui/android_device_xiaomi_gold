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

#include <cutils/properties.h>
#include <linux/capability.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/netlink.h>
#include <linux/xfrm.h>
#include <log/log.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ipsec_multilayer.h"
#include "utils.h"

siptx_req_ipsec_connect_struct TunnelRule[RECORD_COUNT] = {};
siptx_req_ipsec_connect_struct TransportRule[RECORD_COUNT] = {};
extern int record_only;

static void xfrm_tmpl_process(struct xfrm_user_tmpl* tmpls, int len, char* srcbuf, char* dstbuf,
                              __u16 nlmsg_type, struct xfrm_userpolicy_info* xpinfo,
                              struct xfrm_userpolicy_id* xpid) {
    char srcbuf_tun[256] = {0};
    char dstbuf_tun[256] = {0};
    int ret_cmp = 0;
    int ret_add = -1;
    int Twolayer_policy = 0;
    int ret_del = -1;
    int ntmpls = len / static_cast<int>(sizeof(struct xfrm_user_tmpl));
    int i = 0;
    int transport_lable = -1;

    if (ntmpls > 1 && nlmsg_type != XFRM_MSG_DELPOLICY) {
        ALOGD("It is %d-layer ipsec rule\n", ntmpls);
        Twolayer_policy = 1;
    }
    rt_addr_ntoa(tmpls->family, &tmpls->saddr, srcbuf_tun, sizeof(srcbuf_tun));
    rt_addr_ntoa(tmpls->family, &tmpls->id.daddr, dstbuf_tun, sizeof(dstbuf_tun));

    if (tmpls->mode == XFRM_MODE_TUNNEL) {
        if (nlmsg_type == XFRM_MSG_DELPOLICY) {
            ret_del = deleteRuledatabase(TunnelRule, xpid, srcbuf, dstbuf);
            if ((ret_del < RECORD_COUNT) && (ret_del > -1) && !record_only) {
                change1layeripsecrules_xfrm(TransportRule, xpid, srcbuf, dstbuf);
            }
        } else {
            ret_cmp = compare_oldRuledatabase(TunnelRule, xpinfo, srcbuf, dstbuf, srcbuf_tun,
                                              dstbuf_tun, tmpls);
            if (ret_cmp == -1) {
                ret_add = addNewRuledatabase(TunnelRule, xpinfo, srcbuf, dstbuf, srcbuf_tun,
                                             dstbuf_tun, tmpls);
            }

            ALOGD("ret_cmp:%d,ret_add:%d,record_only:%d\n", ret_cmp, ret_add, record_only);
            if (!record_only && ret_add >= 0 && ret_add < RECORD_COUNT) {
                set2layeripsecrules_xfrm(TransportRule, TunnelRule[ret_add], xpinfo->dir, 1);
            }
#ifdef MOBIKE
            if ((ret_cmp - RECORD_COUNT - 1) >= 0 && (ret_cmp - RECORD_COUNT - 1) < RECORD_COUNT) {
                set2layeripsecrules_xfrm(TransportRule, TunnelRule[ret_cmp - RECORD_COUNT - 1],
                                         xpinfo->dir, 1);
            }
#endif
        }
    }

    if (tmpls->mode == XFRM_MODE_TRANSPORT) {
        if (nlmsg_type == XFRM_MSG_DELPOLICY) {
            deleteRuledatabase(TransportRule, xpid, srcbuf, dstbuf);
        } else {
            i = compare_oldRuledatabase(TransportRule, xpinfo, srcbuf, dstbuf, srcbuf_tun,
                                        dstbuf_tun, tmpls);
            if (i == -1) {
                transport_lable = addNewRuledatabase(TransportRule, xpinfo, srcbuf, dstbuf,
                                                     srcbuf_tun, dstbuf_tun, tmpls);
            }
            if ((transport_lable >= 0) && transport_lable < RECORD_COUNT) {
                if ((Twolayer_policy == 0) && !record_only) {
                    set2layeripsecrules_xfrm(TunnelRule, TransportRule[transport_lable],
                                             xpinfo->dir, 0);
                }
            }
        }
    }
}

int xfrm_policy_flush(struct nlmsghdr* n) {
    ALOGD("flush all policy %p\n", n);
    memset(TunnelRule, 0, sizeof(siptx_req_ipsec_connect_struct) * RECORD_COUNT);
    memset(TransportRule, 0, sizeof(siptx_req_ipsec_connect_struct) * RECORD_COUNT);
    return 1;
}

int xfrm_policy_record(struct nlmsghdr* n) {
    ALOGD("record all policy %p\n", n);
    return 1;
}

int xfrm_policy_process(struct nlmsghdr* n) {
    char srcbuf[256] = {0};
    char dstbuf[256] = {0};
    int ret_del = -1;
    struct rtattr* tb[XFRMA_MAX + 1];
    struct rtattr* rta = nullptr;
    struct rtattr* rta_tmpl = nullptr;
    struct xfrm_userpolicy_info* xpinfo = nullptr;
    struct xfrm_user_polexpire* xpexp = nullptr;
    struct xfrm_userpolicy_id* xpid = nullptr;
    int len = static_cast<int>(n->nlmsg_len);
    __u16 f = AF_INET;

    if (n->nlmsg_type == XFRM_MSG_DELPOLICY) {
        xpid = static_cast<struct xfrm_userpolicy_id*>(NLMSG_DATA(n));
        len -= NLMSG_SPACE(sizeof(*xpid));
        f = xpid->sel.family;
        rt_addr_ntoa(f, &xpid->sel.saddr, srcbuf, sizeof(srcbuf));
        rt_addr_ntoa(f, &xpid->sel.daddr, dstbuf, sizeof(dstbuf));
    } else if (n->nlmsg_type == XFRM_MSG_POLEXPIRE) {
        xpexp = static_cast<struct xfrm_user_polexpire*>(NLMSG_DATA(n));
        xpinfo = &xpexp->pol;
        len -= NLMSG_SPACE(sizeof(*xpexp));
    } else {
        xpinfo = static_cast<struct xfrm_userpolicy_info*>(NLMSG_DATA(n));
        len -= NLMSG_SPACE(sizeof(*xpinfo));
        f = xpinfo->sel.family;
        rt_addr_ntoa(f, &xpinfo->sel.saddr, srcbuf, sizeof(srcbuf));
        rt_addr_ntoa(f, &xpinfo->sel.daddr, dstbuf, sizeof(dstbuf));
    }

    if (len < 0) {
        ALOGE("BUG: wrong nlmsg len %d\n", len);
        return -1;
    }

    if (n->nlmsg_type == XFRM_MSG_DELPOLICY) {
        rta = XFRMPID_RTA(xpid);
    } else if (n->nlmsg_type == XFRM_MSG_POLEXPIRE) {
        rta = XFRMPEXP_RTA(xpexp);
    } else {
        rta = XFRMP_RTA(xpinfo);
    }

    parse_rtattr(tb, XFRMA_MAX, rta, len);

    if (tb[XFRMA_TMPL]) {
        rta_tmpl = tb[XFRMA_TMPL];
        xfrm_tmpl_process(static_cast<struct xfrm_user_tmpl*>(RTA_DATA(rta_tmpl)),
                          static_cast<int>(RTA_PAYLOAD(rta)), srcbuf, dstbuf, n->nlmsg_type, xpinfo,
                          xpid);
    } else {
        ALOGD("There is no tmpl policy\n");
        if (n->nlmsg_type == XFRM_MSG_DELPOLICY) {
            deleteRuledatabase(TransportRule, xpid, srcbuf, dstbuf);
            ret_del = deleteRuledatabase(TunnelRule, xpid, srcbuf, dstbuf);
            if ((ret_del < RECORD_COUNT) && (ret_del > -1) && !record_only) {
                change1layeripsecrules_xfrm(TransportRule, xpid, srcbuf, dstbuf);
            }
        }
        return 1;
    }

    return 0;
}
