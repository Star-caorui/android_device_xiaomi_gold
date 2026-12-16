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

#include <linux/xfrm.h>
#include <log/log.h>

#include "utils.h"

int xfrm_state_process(struct nlmsghdr* n) {
    ALOGD("xfrm state: %08x %08x %08x\n", n->nlmsg_len, n->nlmsg_type, n->nlmsg_flags);
    return 0;
}

int xfrm_acquire_process(struct nlmsghdr* n) {
    (void)n;
    ALOGD("xfrm acquire msg");
    return 0;
}
