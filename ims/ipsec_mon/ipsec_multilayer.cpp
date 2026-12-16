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

#include <arpa/inet.h>
#include <cutils/properties.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_addr.h>
#include <linux/if_link.h>
#include <linux/rtnetlink.h>
#include <linux/socket.h>
#include <linux/xfrm.h>
#include <log/log.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "ipsec_multilayer.h"
#include "utils.h"

extern struct rtnl_handle rth;

void rt_addr_ntoa(int af, const void* addr, char* buf, int buflen) {
    switch (af) {
        case AF_INET:
        case AF_INET6:
            inet_ntop(af, addr, buf, static_cast<socklen_t>(buflen));
            break;
    }
}

void rt_addr_aton(int af, const char* srcaddr, void* dstbuf) {
    switch (af) {
        case AF_INET:
        case AF_INET6:
            inet_pton(af, srcaddr, dstbuf);
            break;
    }
}

int compre_ip(__u16 family, xfrm_address_t* srcip, xfrm_address_t* dstip) {
    switch (family) {
        case AF_INET:
            return (dstip->a4 == srcip->a4);
        case AF_INET6:
            return memcmp(srcip->a6, dstip->a6, 16) == 0;
        default:
            return 0;
    }
}

void ipsectostr(char* str, __u8 proto) {
    switch (proto) {
        case IPPROTO_ESP:
            memcpy(str, "esp", strlen("esp"));
            break;
        case IPPROTO_AH:
            memcpy(str, "ah", strlen("ah"));
            break;
        case IPPROTO_COMP:
            memcpy(str, "comp", strlen("comp"));
            break;
        default:
            break;
    }
}

int deleteRuledatabase(siptx_req_ipsec_connect_struct* Ruledatabase,
                       struct xfrm_userpolicy_id* xpid, char* srcbuf, char* dstbuf) {
    if ((xpid->dir != XFRM_POLICY_OUT) && (xpid->dir != XFRM_POLICY_IN)) {
        ALOGD(" deleteRuledatabase: rule dir:%u, just ignore it\n", xpid->dir);
        return -1;
    }

    for (int i = 0; i < RECORD_COUNT; i++) {
        siptx_req_ipsec_connect_struct* tmp = Ruledatabase + i;
        if (tmp->used == 0 || xpid->dir != tmp->dir) {
            continue;
        }

        if ((strcmp(tmp->local_ip_c, srcbuf) == 0) && (strcmp(tmp->target_ip_s, dstbuf) == 0) &&
            (tmp->proto == xpid->sel.proto) && xpid->sel.prefixlen_s == tmp->pref_s &&
            xpid->sel.prefixlen_d == tmp->pref_d && xpid->dir == tmp->dir &&
            tmp->local_port_c == ntohs(xpid->sel.sport) &&
            tmp->target_port_s == ntohs(xpid->sel.dport)) {
            if (tmp->dir == XFRM_POLICY_OUT) {
                char ifname[IFNAMSIZ] = {0};
                if (getifbyaddr(ifname, tmp->local_ip_c, tmp->pref_s, tmp->family)) {
                    disable_interface_forward(tmp->local_ip_c, tmp->pref_s, tmp->target_ip_s,
                                              tmp->pref_d, tmp->family, ifname);
                } else {
                    ALOGE("getifbyaddr failed, interface cannot forward\n");
                }
            }
            memset(tmp, 0, sizeof(siptx_req_ipsec_connect_struct));
            return i;
        }
    }
    return RECORD_COUNT;
}

int compare_oldRuledatabase(siptx_req_ipsec_connect_struct* Ruledatabase,
                            struct xfrm_userpolicy_info* xpinfo, char* srcbuf, char* dstbuf,
                            char* srcbuf_tun, char* dstbuf_tun, struct xfrm_user_tmpl* tmpl) {
    int ret = -1;
    int ignore_proto_spi_port = 1;

    if ((xpinfo->dir != XFRM_POLICY_OUT) && (xpinfo->dir != XFRM_POLICY_IN)) {
        ALOGD(" addNewRuledatabase: rule dir:%u, just ignore it\n", xpinfo->dir);
        return -2;
    }

    for (int i = 0; i < RECORD_COUNT; i++) {
        siptx_req_ipsec_connect_struct* tmp = Ruledatabase + i;
        if (tmp->used == 0 || xpinfo->dir != tmp->dir) {
            continue;
        }
        if (tmpl->mode == XFRM_MODE_TRANSPORT) {
            ignore_proto_spi_port = (tmp->proto == xpinfo->sel.proto &&
                                     tmp->local_port_c == ntohs(xpinfo->sel.sport) &&
                                     tmp->target_port_s == ntohs(xpinfo->sel.dport));
        } else {
            ignore_proto_spi_port = (strcmp(tmp->tunnel_ip_s, srcbuf_tun) == 0) &&
                                    (strcmp(tmp->tunnel_ip_d, dstbuf_tun) == 0);
        }

        if (compare_ip_for_prefix(tmp->family, tmp->local_ip_c, tmp->pref_s, xpinfo->sel.family,
                                  srcbuf, xpinfo->sel.prefixlen_s) &&
            compare_ip_for_prefix(tmp->family, tmp->target_ip_s, tmp->pref_d, xpinfo->sel.family,
                                  dstbuf, xpinfo->sel.prefixlen_d)) {
            if (ignore_proto_spi_port) {
                ret = i;
            } else if (tmpl->mode == XFRM_MODE_TUNNEL) {
                ret = i + RECORD_COUNT + 1;
            }

            if (ret) {
                tmp->used = 1;
                tmp->family = xpinfo->sel.family;
                memcpy(tmp->tunnel_ip_s, srcbuf_tun, 256);
                memcpy(tmp->tunnel_ip_d, dstbuf_tun, 256);
            }
        }
    }
    return ret;
}

int addNewRuledatabase(siptx_req_ipsec_connect_struct* Ruledatabase,
                       struct xfrm_userpolicy_info* xpinfo, char* srcbuf, char* dstbuf,
                       char* srcbuf_tun, char* dstbuf_tun, struct xfrm_user_tmpl* tmpl) {
    for (int i = 0; i < RECORD_COUNT; i++) {
        siptx_req_ipsec_connect_struct* tmp = Ruledatabase + i;
        if (tmp->used == 0) {
            tmp->local_spi_c = ntohl(tmpl->id.spi);
            strlcpy(tmp->local_ip_c, srcbuf, sizeof(tmp->local_ip_c));
            strlcpy(tmp->target_ip_s, dstbuf, sizeof(tmp->target_ip_s));
            tmp->proto = xpinfo->sel.proto;
            tmp->pref_s = xpinfo->sel.prefixlen_s;
            tmp->pref_d = xpinfo->sel.prefixlen_d;
            tmp->sport_mask = xpinfo->sel.sport_mask;
            tmp->dport_mask = xpinfo->sel.dport_mask;
            tmp->ifindex = xpinfo->sel.ifindex;
            tmp->dir = xpinfo->dir;
            tmp->local_port_c = ntohs(xpinfo->sel.sport);
            tmp->target_port_s = ntohs(xpinfo->sel.dport);
            tmp->request_id = tmpl->reqid;
            tmp->ipsec_type = tmpl->id.proto;
            tmp->used = 1;
            tmp->family = xpinfo->sel.family;
            tmp->priority = xpinfo->priority;
            tmp->tunnel_family = tmpl->family;
            tmp->user = xpinfo->sel.user;
            memcpy(tmp->tunnel_ip_s, srcbuf_tun, 256);
            memcpy(tmp->tunnel_ip_d, dstbuf_tun, 256);
            return i;
        }
    }
    return -1;
}

static int addattr_l(struct nlmsghdr* n, int maxlen, int type, const void* data, int alen) {
    int len = RTA_LENGTH(alen);
    struct rtattr* rta;

    if (NLMSG_ALIGN(n->nlmsg_len) + RTA_ALIGN(len) > static_cast<unsigned int>(maxlen)) {
        ALOGD("addattr_l ERROR: message exceeded bound of %d,nlmsg_len:%d,len:%d\n", maxlen,
              NLMSG_ALIGN(n->nlmsg_len), RTA_ALIGN(len));
        return -1;
    }

    rta = NLMSG_TAIL(n);
    rta->rta_type = static_cast<unsigned short>(type);
    rta->rta_len = static_cast<unsigned short>(len);
    memcpy(RTA_DATA(rta), data, static_cast<size_t>(alen));
    n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + RTA_ALIGN(len);
    return 0;
}

void set2layeripsecrules_xfrm(siptx_req_ipsec_connect_struct* Tunndatabse,
                              siptx_req_ipsec_connect_struct Transdata_var, __u8 dir,
                              int Handover) {
    int should_2layer = 0;
    struct req_handle req;
    char tmpls_buf[XFRM_TMPLS_BUF_SIZE];
    struct xfrm_user_tmpl* tmpl;
    int tmpls_len = 0;

    memset(&req, 0, sizeof(req));
    memset(&tmpls_buf, 0, sizeof(tmpls_buf));

    req.n.nlmsg_len = NLMSG_LENGTH(sizeof(req.xpinfo));
    req.n.nlmsg_flags = NLM_F_REQUEST;
    req.n.nlmsg_type = XFRM_MSG_UPDPOLICY;

    req.xpinfo.lft.soft_byte_limit = XFRM_INF;
    req.xpinfo.lft.hard_byte_limit = XFRM_INF;
    req.xpinfo.lft.soft_packet_limit = XFRM_INF;
    req.xpinfo.lft.hard_packet_limit = XFRM_INF;
    req.xpinfo.sel.dport_mask = ~static_cast<__u16>(0);
    req.xpinfo.sel.sport_mask = ~static_cast<__u16>(0);

    for (int i = 0; i < RECORD_COUNT; i++) {
        siptx_req_ipsec_connect_struct* tmp = Tunndatabse + i;
        if (tmp->dir != dir || tmp->used == 0) {
            continue;
        }
        switch (dir) {
            case XFRM_POLICY_OUT:
                if (!Handover) {
                    should_2layer = compare_ip_for_prefix(tmp->family, tmp->local_ip_c, tmp->pref_s,
                                                          Transdata_var.family,
                                                          Transdata_var.local_ip_c,
                                                          Transdata_var.pref_s) &&
                                    strcmp(tmp->tunnel_ip_s, Transdata_var.local_ip_c) != 0;
                } else {
                    should_2layer = compare_ip_for_prefix(tmp->family, tmp->local_ip_c, tmp->pref_s,
                                                          Transdata_var.family,
                                                          Transdata_var.local_ip_c,
                                                          Transdata_var.pref_s) &&
                                    strcmp(Transdata_var.tunnel_ip_s, tmp->local_ip_c) != 0;
                }
                break;
            case XFRM_POLICY_IN:
                if (!Handover) {
                    should_2layer = compare_ip_for_prefix(tmp->family, tmp->target_ip_s,
                                                          tmp->pref_d, Transdata_var.family,
                                                          Transdata_var.target_ip_s,
                                                          Transdata_var.pref_d) &&
                                    strcmp(tmp->tunnel_ip_d, Transdata_var.target_ip_s) != 0;
                } else {
                    should_2layer = compare_ip_for_prefix(tmp->family, tmp->target_ip_s,
                                                          tmp->pref_d, Transdata_var.family,
                                                          Transdata_var.target_ip_s,
                                                          Transdata_var.pref_d) &&
                                    strcmp(Transdata_var.tunnel_ip_d, tmp->target_ip_s) != 0;
                }
                break;
            default:
                break;
        }
        if (should_2layer == 0) {
            ALOGD("no tunnel rule is matched\n");
            continue;
        }

        if (tmp->dir == XFRM_POLICY_OUT) {
            char ifname[IFNAMSIZ] = {0};
            if (!Handover) {
                if (getifbyaddr(ifname, Transdata_var.local_ip_c, Transdata_var.pref_s,
                                Transdata_var.family)) {
                    enable_interface_forward(Transdata_var.local_ip_c, Transdata_var.pref_s,
                                             Transdata_var.target_ip_s, Transdata_var.pref_d,
                                             tmp->tunnel_ip_s, tmp->tunnel_ip_d,
                                             Transdata_var.family, ifname);
                } else {
                    ALOGE("getifbyaddr failed, interface cannot forward\n");
                }
                continue;
            } else {
                if (getifbyaddr(ifname, tmp->local_ip_c, tmp->pref_s, tmp->family)) {
                    enable_interface_forward(tmp->local_ip_c, tmp->pref_s, tmp->target_ip_s,
                                             tmp->pref_d, Transdata_var.tunnel_ip_s,
                                             Transdata_var.tunnel_ip_d, tmp->family, ifname);
                } else {
                    ALOGE("getifbyaddr failed, interface cannot forward\n");
                }
                continue;
            }
        }

        req.xpinfo.dir = dir;
        tmpl = reinterpret_cast<struct xfrm_user_tmpl*>(tmpls_buf + tmpls_len);
        tmpl->family = tmp->family;
        tmpl->mode = XFRM_MODE_TRANSPORT;
        tmpl->aalgos = ~static_cast<__u32>(0);
        tmpl->ealgos = ~static_cast<__u32>(0);
        tmpl->calgos = ~static_cast<__u32>(0);

        if (!Handover) {
            tmpl->reqid = Transdata_var.request_id;
            tmpl->id.proto = Transdata_var.ipsec_type;
        } else {
            tmpl->reqid = tmp->request_id;
            tmpl->id.proto = tmp->ipsec_type;
        }

        tmpls_len += static_cast<int>(sizeof(*tmpl));
        tmpl = reinterpret_cast<struct xfrm_user_tmpl*>(tmpls_buf + tmpls_len);
        tmpl->mode = XFRM_MODE_TUNNEL;
        tmpl->aalgos = ~static_cast<__u32>(0);
        tmpl->ealgos = ~static_cast<__u32>(0);
        tmpl->calgos = ~static_cast<__u32>(0);
        if (!Handover) {
            tmpl->reqid = tmp->request_id;
            tmpl->id.proto = tmp->ipsec_type;
            tmpl->family = tmp->tunnel_family;
            rt_addr_aton(tmpl->family, tmp->tunnel_ip_s, &tmpl->saddr);
            rt_addr_aton(tmpl->family, tmp->tunnel_ip_d, &tmpl->id.daddr);
            rt_addr_aton(Transdata_var.family, Transdata_var.local_ip_c, &req.xpinfo.sel.saddr);
            rt_addr_aton(Transdata_var.family, Transdata_var.target_ip_s, &req.xpinfo.sel.daddr);
            req.xpinfo.sel.prefixlen_s = Transdata_var.pref_s;
            req.xpinfo.sel.prefixlen_d = Transdata_var.pref_d;
            req.xpinfo.sel.sport = htons(static_cast<uint16_t>(Transdata_var.local_port_c));
            req.xpinfo.sel.dport = htons(static_cast<uint16_t>(Transdata_var.target_port_s));
            req.xpinfo.sel.proto = Transdata_var.proto;
            req.xpinfo.sel.family = Transdata_var.family;
            req.xpinfo.priority = 1000;
            req.xpinfo.sel.dport_mask = Transdata_var.dport_mask;
            req.xpinfo.sel.sport_mask = Transdata_var.sport_mask;
            req.xpinfo.sel.ifindex = Transdata_var.ifindex;
            req.xpinfo.sel.user = Transdata_var.user;
        } else {
            tmpl->reqid = Transdata_var.request_id;
            tmpl->family = Transdata_var.tunnel_family;
            tmpl->id.proto = Transdata_var.ipsec_type;
            rt_addr_aton(tmpl->family, Transdata_var.tunnel_ip_s, &tmpl->saddr);
            rt_addr_aton(tmpl->family, Transdata_var.tunnel_ip_d, &tmpl->id.daddr);
            rt_addr_aton(tmp->family, tmp->local_ip_c, &req.xpinfo.sel.saddr);
            rt_addr_aton(tmp->family, tmp->target_ip_s, &req.xpinfo.sel.daddr);
            req.xpinfo.sel.prefixlen_s = tmp->pref_s;
            req.xpinfo.sel.prefixlen_d = tmp->pref_d;
            req.xpinfo.sel.sport = htons(static_cast<uint16_t>(tmp->local_port_c));
            req.xpinfo.sel.dport = htons(static_cast<uint16_t>(tmp->target_port_s));
            req.xpinfo.sel.proto = tmp->proto;
            req.xpinfo.sel.family = tmp->family;
            req.xpinfo.priority = 1000;
            req.xpinfo.sel.dport_mask = tmp->dport_mask;
            req.xpinfo.sel.sport_mask = tmp->sport_mask;
            req.xpinfo.sel.ifindex = tmp->ifindex;
            req.xpinfo.sel.user = tmp->user;
        }

        tmpls_len += static_cast<int>(sizeof(*tmpl));
        if (tmpls_len > 0) {
            addattr_l(&req.n, sizeof(req), XFRMA_TMPL, tmpls_buf, tmpls_len);
        }
        if (send(rth.fd, &req, sizeof(req), 0) < 0) {
            ALOGD("set2layeripsecrules_xfrm send failed,errno:%d", errno);
        }
        if (req.xpinfo.dir == XFRM_POLICY_IN) {
            req.xpinfo.dir = XFRM_POLICY_FWD;
            if (send(rth.fd, &req, sizeof(req), 0) < 0) {
                ALOGD("set2layeripsecrules_xfrm send POLICY_FWD failed,errno:%d", errno);
            }
        }
        tmpls_len = 0;
        req.n.nlmsg_len = NLMSG_LENGTH(sizeof(req.xpinfo));
        memset(&tmpls_buf, 0, sizeof(tmpls_buf));
    }
}

void change1layeripsecrules_xfrm(siptx_req_ipsec_connect_struct* Transdatabase,
                                 struct xfrm_userpolicy_id* xpid, char* srcbuf, char* dstbuf) {
    struct req_handle req;
    char tmpls_buf[XFRM_TMPLS_BUF_SIZE];
    struct xfrm_user_tmpl* tmpl;
    int tmpls_len = 0;

    memset(&req, 0, sizeof(req));
    memset(&tmpls_buf, 0, sizeof(tmpls_buf));

    req.n.nlmsg_len = NLMSG_LENGTH(sizeof(req.xpinfo));
    req.n.nlmsg_flags = NLM_F_REQUEST;
    req.n.nlmsg_type = XFRM_MSG_UPDPOLICY;

    req.xpinfo.lft.soft_byte_limit = XFRM_INF;
    req.xpinfo.lft.hard_byte_limit = XFRM_INF;
    req.xpinfo.lft.soft_packet_limit = XFRM_INF;
    req.xpinfo.lft.hard_packet_limit = XFRM_INF;

    if (xpid->dir != XFRM_POLICY_OUT && xpid->dir != XFRM_POLICY_IN) {
        return;
    }

    for (int i = 0; i < RECORD_COUNT; i++) {
        siptx_req_ipsec_connect_struct* tmp = Transdatabase + i;
        if (tmp->dir != xpid->dir || tmp->used == 0) {
            continue;
        }
        int should_1layer =
                compare_ip_for_prefix(tmp->family, tmp->local_ip_c, tmp->pref_s, xpid->sel.family,
                                      srcbuf, xpid->sel.prefixlen_s) &&
                compare_ip_for_prefix(tmp->family, tmp->target_ip_s, tmp->pref_d, xpid->sel.family,
                                      dstbuf, xpid->sel.prefixlen_d);
        if (!should_1layer) {
            continue;
        }

        if (tmp->dir == XFRM_POLICY_OUT) {
            char ifname[IFNAMSIZ] = {0};
            if (getifbyaddr(ifname, tmp->local_ip_c, tmp->pref_s, tmp->family)) {
                disable_interface_forward(tmp->local_ip_c, tmp->pref_s, tmp->target_ip_s,
                                          tmp->pref_d, tmp->family, ifname);
            } else {
                ALOGE("getifbyaddr failed, interface cannot forward\n");
            }
        }

        req.xpinfo.dir = xpid->dir;
        tmpl = reinterpret_cast<struct xfrm_user_tmpl*>(tmpls_buf + tmpls_len);
        tmpl->family = tmp->family;
        tmpl->mode = XFRM_MODE_TRANSPORT;
        tmpl->aalgos = ~static_cast<__u32>(0);
        tmpl->ealgos = ~static_cast<__u32>(0);
        tmpl->calgos = ~static_cast<__u32>(0);
        tmpl->reqid = tmp->request_id;
        tmpl->id.proto = tmp->ipsec_type;
        rt_addr_aton(tmp->family, tmp->local_ip_c, &req.xpinfo.sel.saddr);
        rt_addr_aton(tmp->family, tmp->target_ip_s, &req.xpinfo.sel.daddr);
        req.xpinfo.sel.prefixlen_s = tmp->pref_s;
        req.xpinfo.sel.prefixlen_d = tmp->pref_d;
        req.xpinfo.sel.sport = htons(static_cast<uint16_t>(tmp->local_port_c));
        req.xpinfo.sel.dport = htons(static_cast<uint16_t>(tmp->target_port_s));
        req.xpinfo.sel.proto = tmp->proto;
        req.xpinfo.sel.family = tmp->family;
        req.xpinfo.priority = 1000;
        req.xpinfo.sel.dport_mask = tmp->dport_mask;
        req.xpinfo.sel.sport_mask = tmp->sport_mask;
        req.xpinfo.sel.ifindex = tmp->ifindex;
        req.xpinfo.sel.user = tmp->user;

        tmpls_len += static_cast<int>(sizeof(*tmpl));
        if (tmpls_len > 0) {
            addattr_l(&req.n, sizeof(req), XFRMA_TMPL, tmpls_buf, tmpls_len);
        }
        if (send(rth.fd, &req, sizeof(req), 0) < 0) {
            ALOGD("change1layeripsecrules_xfrm send failed,errno:%d", errno);
        }
        if (req.xpinfo.dir == XFRM_POLICY_IN) {
            req.xpinfo.dir = XFRM_POLICY_FWD;
            if (send(rth.fd, &req, sizeof(req), 0) < 0) {
                ALOGD("change1layeripsecrules_xfrm send POLICY_FWD failed,errno:%d", errno);
            }
        }
        tmpls_len = 0;
        memset(&tmpls_buf, 0, sizeof(tmpls_buf));
        req.n.nlmsg_len = NLMSG_LENGTH(sizeof(req.xpinfo));
    }
}

int compare_ip_for_prefix(int family1, const char* ip1, int pfix1, int family2, const char* ip2,
                          int pfix2) {
    unsigned char ip1_data[128] = {0};
    unsigned char ip2_data[128] = {0};
    unsigned int* ip1_ptr = reinterpret_cast<unsigned int*>(&ip1_data[0]);
    unsigned int* ip2_ptr = reinterpret_cast<unsigned int*>(&ip2_data[0]);
    int min_pfix = pfix1 < pfix2 ? pfix1 : pfix2;

    if (family1 != family2) {
        return 0;
    }
    if (min_pfix > 128) {
        return 0;
    }
    if (min_pfix <= 0) {
        return 1;
    }
    if (!inet_pton(family1, ip1, ip1_ptr)) {
        return 0;
    }
    if (!inet_pton(family2, ip2, ip2_ptr)) {
        return 0;
    }

    while (min_pfix > 0) {
        if (min_pfix - 32 >= 0) {
            if (*ip1_ptr != *ip2_ptr) {
                return 0;
            }
        } else {
            unsigned int ip_num = (*ip1_ptr ^ *ip2_ptr);
            return !(ip_num & htonl(0xFFFFFFFFu << (32 - min_pfix)));
        }
        ip1_ptr += 1;
        ip2_ptr += 1;
        min_pfix -= 32;
    }
    return 1;
}
