/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "mtk_bt_vendor"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <log/log.h>

#include "mtk_bt.h"

namespace mtk_bt {

namespace {

constexpr char kDevice[] = "/dev/stpbt";
constexpr int kOpenAttempts = 3;
constexpr useconds_t kOpenRetryDelayUs = 1000 * 1000;

// connectivity/bt/mt66xx: the character device's ioctls.
constexpr uint8_t kComboIocMagic = 0xb0;
constexpr unsigned long kIoctlHostDebug = _IOW(kComboIocMagic, 4, void*);
constexpr unsigned long kIoctlInternalTx = _IOW(kComboIocMagic, 5, void*);
constexpr unsigned long kIoctlFinderMode = _IOW(kComboIocMagic, 6, void*);

// Vendor command that carries the finder EIDs: H4 command, opcode 0xfd64,
// then the sub-command 0x05, the segment and the data length.
constexpr size_t kEidsMaxData = 249;

}  // namespace

int OpenUart() {
    Context& ctx = context();
    if (ctx.fd >= 0) {
        close(ctx.fd);
        ctx.fd = -1;
    }
    for (int attempt = 0; attempt < kOpenAttempts; attempt++) {
        ctx.fd = open(kDevice, O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (ctx.fd >= 0) return ctx.fd;
        int err = errno;
        ALOGE("Can't open %s: %s (%d)", kDevice, strerror(err), err);
        usleep(kOpenRetryDelayUs);
    }
    return -1;
}

void CloseUart(bool keep_finder_mode) {
    Context& ctx = context();
    if (ctx.fd < 0) {
        ctx.fd = -1;
        return;
    }
    if (!keep_finder_mode) SetFinderMode(0);
    close(ctx.fd);
    ctx.fd = -1;
}

int SetBtHostDebug(void* param) {
    int fd = context().fd;
    if (fd < 0) {
        ALOGE("%s: Bluetooth is not open", __func__);
        return -1;
    }
    if (ioctl(fd, kIoctlHostDebug, param) < 0) {
        int err = errno;
        ALOGE("%s: %s (%d)", __func__, strerror(err), err);
        return err;
    }
    return 0;
}

int SetFinderMode(uint8_t mode) {
    int ret = ioctl(context().fd, kIoctlFinderMode, &mode);
    if (ret != 0) {
        int err = errno;
        ALOGW("%s(%u): %s (%d)", __func__, mode, strerror(err), err);
    }
    return ret;
}

int SetFinderEids(const uint8_t* param) {
    if (param == nullptr) return -1;
    // The parameter holds the data at offset 0, its length (u16) at 0xf0 and
    // the segment number at 0xf4.
    uint16_t len;
    uint32_t segment;
    memcpy(&len, param + 0xf0, sizeof(len));
    memcpy(&segment, param + 0xf4, sizeof(segment));
    if (len > kEidsMaxData) {
        ALOGE("%s: %u bytes is too long", __func__, len);
        return -1;
    }

    uint8_t packet[256] = {0x01, 0x64, 0xfd, 0, 0x05};
    packet[3] = static_cast<uint8_t>(len + 3);
    packet[5] = static_cast<uint8_t>(segment);
    packet[6] = static_cast<uint8_t>(len);
    memcpy(packet + 7, param, len);
    ALOGD("%s: segment %u, %u bytes", __func__, segment, len);
    return SendInternalCommand(packet, sizeof(packet));
}

// Hands an H4 command to the driver, which sends it and consumes the event.
int SendInternalCommand(const uint8_t* packet, size_t len) {
    if (packet == nullptr || len < 3) return -1;
    int ret = ioctl(context().fd, kIoctlInternalTx, packet);
    if (ret != 0) {
        int err = errno;
        ALOGW("Internal command 0x%02x%02x: %s (%d)", packet[2], packet[1], strerror(err), err);
    }
    return ret;
}

}  // namespace mtk_bt
