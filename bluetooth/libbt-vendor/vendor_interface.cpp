/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "mtk_bt_vendor"

#include <algorithm>

#include <log/log.h>

#include "mtk_bt.h"

namespace mtk_bt {

Context& context() {
    static Context ctx;
    return ctx;
}

namespace {

constexpr uint32_t kLpmIdleTimeoutMs = 5000;

int Init(const bt_vendor_callbacks_t* callbacks, unsigned char* local_bdaddr) {
    Context& ctx = context();
    ctx.callbacks = callbacks;
    ctx.local_addr = {};
    if (local_bdaddr != nullptr) std::copy_n(local_bdaddr, kBdAddrLen, ctx.local_addr.begin());
    return 0;
}

int Op(bt_vendor_opcode_t opcode, void* param) {
    switch (static_cast<int>(opcode)) {
        case BT_VND_OP_POWER_CTRL:
            if (param == nullptr) return -1;
            // Opening and closing /dev/stpbt powers the controller.
            ALOGD("Power %s", *static_cast<int*>(param) == BT_VND_PWR_ON ? "on" : "off");
            return 0;
        case BT_VND_OP_FW_CFG:
            return ConfigureFirmware();
        case BT_VND_OP_SCO_CFG:
            return 0;
        case BT_VND_OP_USERIAL_OPEN:
            if (param == nullptr) return -1;
            static_cast<int*>(param)[0] = OpenUart();
            return 1;
        case BT_VND_OP_USERIAL_CLOSE:
            // The HAL passes no parameter: a normal close, which also turns
            // finder mode off. A non-zero flag keeps it on.
            CloseUart(param != nullptr && *static_cast<uint8_t*>(param) != 0);
            return 0;
        case BT_VND_OP_GET_LPM_IDLE_TIMEOUT:
            if (param == nullptr) return -1;
            *static_cast<uint32_t*>(param) = kLpmIdleTimeoutMs;
            return 0;
        case BT_VND_OP_LPM_SET_MODE:
            if (param == nullptr) return -1;
            ALOGD("Low power mode %u", *static_cast<uint8_t*>(param));
            return 0;
        case BT_VND_OP_LPM_WAKE_SET_STATE:
            return 0;
        case BT_VND_OP_EPILOG: {
            const bt_vendor_callbacks_t* cb = context().callbacks;
            if (cb != nullptr && cb->epilog_cb != nullptr) cb->epilog_cb(BT_VND_OP_RESULT_SUCCESS);
            return 0;
        }
        case kOpSetBtHost:
            if (param == nullptr) return -1;
            return SetBtHostDebug(param);
        case kOpSetFinderEids:
            if (param == nullptr) return -1;
            return SetFinderEids(static_cast<const uint8_t*>(param));
        case kOpSetFinderMode:
            if (param == nullptr) return -1;
            return SetFinderMode(*static_cast<uint8_t*>(param));
        default:
            ALOGW("Unsupported operation %d", opcode);
            return -1;
    }
}

void Cleanup() {
    StopFirmwareSetup();
    context().callbacks = nullptr;
}

}  // namespace

}  // namespace mtk_bt

extern "C" const bt_vendor_interface_t BLUETOOTH_VENDOR_LIB_INTERFACE = {
        sizeof(bt_vendor_interface_t),
        mtk_bt::Init,
        mtk_bt::Op,
        mtk_bt::Cleanup,
};
