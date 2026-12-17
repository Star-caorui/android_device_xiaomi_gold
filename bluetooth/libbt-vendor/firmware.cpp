/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "mtk_bt_vendor"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <cutils/properties.h>
#include <log/log.h>

#include "mtk_bt.h"

namespace mtk_bt {

namespace {

constexpr uint32_t kMt6833 = 0x6833;

constexpr char kConfigFile[] = "/vendor/firmware/BT_FW.cfg";
constexpr char kPipProp[] = "persist.vendor.bt.pip.enable";
constexpr char kSspDebugProp[] = "persist.vendor.bt.sspdebug.enable";

constexpr auto kCommandTimeout = std::chrono::seconds(2);
constexpr int kCommandBufferSize = 266;  // HC_BT_HDR and the largest command
constexpr uint16_t kMsgStackToHcHciCmd = 0x2000;

constexpr uint8_t kEventCommandComplete = 0x0e;
constexpr uint8_t kEventCommandStatus = 0x0f;

constexpr uint16_t kOpSetLocalBdAddr = 0xfc1a;
constexpr uint16_t kOpSetRadio = 0xfc79;
constexpr uint16_t kOpSetRadioTotal = 0xfc2d;
constexpr uint16_t kOpSetTxPowerOffset = 0xfc93;
constexpr uint16_t kOpSetSleepTimeout = 0xfc7a;
constexpr uint16_t kOpReset = 0x0c03;
constexpr uint16_t kOpSetPip = 0xfcc5;
constexpr uint16_t kOpWriteSspDebugMode = 0x1804;
constexpr uint16_t kOpFwAssert = 0xfd5b;

enum class State { kIdle, kWaiting, kSuccess, kError, kExit };

struct Setup {
    std::mutex lock;
    std::condition_variable cv;
    State state = State::kIdle;
    uint16_t opcode = 0;

    pthread_t thread;
    bool running = false;
    bool supported = false;
    NvramRecord nvram{};
};

Setup& setup() {
    static Setup s;
    return s;
}

const bt_vendor_callbacks_t* callbacks() {
    return context().callbacks;
}

// Called by the HAL with the event that answers our last command.
void OnCommandEvent(void* p) {
    if (p == nullptr) return;
    auto* event = static_cast<HC_BT_HDR*>(p);
    const uint8_t* data = event->data + event->offset;
    // Command Complete: code, length, credits, opcode, status.
    // Command Status: code, length, status, credits, opcode.
    int opcode = -1, status = 0;
    if (event->len >= 6 && data[0] == kEventCommandComplete) {
        opcode = data[3] | (data[4] << 8);
        status = data[5];
    } else if (event->len >= 6 && data[0] == kEventCommandStatus) {
        opcode = data[4] | (data[5] << 8);
    }
    const bt_vendor_callbacks_t* cb = callbacks();
    if (cb != nullptr && cb->dealloc != nullptr) cb->dealloc(event);

    Setup& s = setup();
    std::lock_guard<std::mutex> guard(s.lock);
    if (s.state != State::kWaiting) return;
    bool ok = opcode == s.opcode && status == 0;
    if (!ok) ALOGE("Command 0x%04x failed: event for 0x%04x, status 0x%02x", s.opcode, opcode, status);
    s.state = ok ? State::kSuccess : State::kError;
    s.cv.notify_all();
}

// Builds the command in a buffer from the HAL and hands it over.
bool Transmit(uint16_t opcode, const uint8_t* params, uint8_t len) {
    const bt_vendor_callbacks_t* cb = callbacks();
    if (cb == nullptr || cb->alloc == nullptr || cb->dealloc == nullptr || cb->xmit_cb == nullptr) {
        ALOGE("No HAL callbacks");
        return false;
    }
    auto* buf = static_cast<HC_BT_HDR*>(cb->alloc(kCommandBufferSize));
    if (buf == nullptr) {
        ALOGE("Can't allocate a command buffer");
        return false;
    }
    buf->event = kMsgStackToHcHciCmd;
    buf->len = 3 + len;
    buf->offset = 0;
    buf->layer_specific = 0;
    buf->data[0] = opcode & 0xff;
    buf->data[1] = opcode >> 8;
    buf->data[2] = len;
    if (len > 0) memcpy(&buf->data[3], params, len);

    if (!cb->xmit_cb(opcode, buf, OnCommandEvent)) {
        ALOGE("Can't send command 0x%04x", opcode);
        cb->dealloc(buf);
        return false;
    }
    return true;
}

// Sends one command and waits for its event.
bool Command(uint16_t opcode, const uint8_t* params, uint8_t len) {
    Setup& s = setup();
    {
        std::lock_guard<std::mutex> guard(s.lock);
        if (s.state == State::kExit) return false;
        s.state = State::kWaiting;
        s.opcode = opcode;
    }
    ALOGD("Command 0x%04x, %u bytes", opcode, len);
    if (!Transmit(opcode, params, len)) {
        std::lock_guard<std::mutex> guard(s.lock);
        if (s.state == State::kWaiting) s.state = State::kError;
        return false;
    }

    std::unique_lock<std::mutex> guard(s.lock);
    if (!s.cv.wait_for(guard, kCommandTimeout, [&] { return s.state != State::kWaiting; })) {
        ALOGE("Command 0x%04x timed out, asserting the firmware", opcode);
        s.state = State::kError;
        s.opcode = kOpFwAssert;
        guard.unlock();
        Transmit(kOpFwAssert, nullptr, 0);
        return false;
    }
    if (s.state == State::kExit) ALOGW("Firmware setup stopped");
    return s.state == State::kSuccess;
}

bool Command(uint16_t opcode, const std::vector<uint8_t>& params) {
    if (params.size() > UINT8_MAX) {
        ALOGE("Command 0x%04x has %zu parameter bytes", opcode, params.size());
        return false;
    }
    return Command(opcode, params.data(), static_cast<uint8_t>(params.size()));
}

std::vector<uint8_t> Slice(const NvramRecord& nv, size_t offset, size_t len) {
    return {nv.begin() + offset, nv.begin() + offset + len};
}

bool PropertyIsOne(const char* name) {
    char buf[PROPERTY_VALUE_MAX];
    property_get(name, buf, "");
    return strcmp(buf, "1") == 0;
}

bool SetLocalBdAddr(const NvramRecord& nv) {
    BdAddr addr;
    std::copy_n(nv.begin() + nv::kAddr, kBdAddrLen, addr.begin());
    if (addr == kMt6833DefaultAddr || addr == BdAddr{}) {
        ALOGW("The NVRAM record holds no real Bluetooth address, writing it back as is");
        WriteNvramAddress(nv);
    }
    ALOGI("Bluetooth address %02x:%02x:%02x:XX:XX:XX", addr[0], addr[1], addr[2]);
    std::vector<uint8_t> params(addr.rbegin(), addr.rend());
    return Command(kOpSetLocalBdAddr, params);
}

bool SetRadio(const NvramRecord& nv) {
    std::vector<uint8_t> params = Slice(nv, nv::kRadio, 6);
    params.push_back(nv[nv::kRadioExt]);
    params.push_back(nv[nv::kRadioExt + 1]);
    return Command(kOpSetRadio, params);
}

bool SetRadioTotal(const NvramRecord& nv) {
    std::vector<uint8_t> params = {0x00};
    std::vector<uint8_t> total = Slice(nv, nv::kRadioTotal, 254);
    params.insert(params.end(), total.begin(), total.end());
    return Command(kOpSetRadioTotal, params);
}

bool SetTxPowerOffset(const NvramRecord& nv) {
    return Command(kOpSetTxPowerOffset, Slice(nv, nv::kTxPwrChComp, 96));
}

bool SetSleepTimeout(const NvramRecord& nv) {
    return Command(kOpSetSleepTimeout, Slice(nv, nv::kSleep, 7));
}

bool Reset(const NvramRecord&) {
    return Command(kOpReset, nullptr, 0);
}

bool SetPip(const NvramRecord& nv) {
    if (!PropertyIsOne(kPipProp)) return true;
    return Command(kOpSetPip, Slice(nv, nv::kPip, 2));
}

bool SetSspDebugMode(const NvramRecord&) {
    if (!PropertyIsOne(kSspDebugProp)) return true;
    const uint8_t enable = 0x01;
    return Command(kOpWriteSspDebugMode, &enable, 1);
}

// Asks the driver to query the dynamic TX power setting. The connac1 driver
// does not support this; its result never fails the setup.
bool DynamicAdjustTxPower(const NvramRecord&) {
    if (context().fd < 0) {
        ALOGW("%s: Bluetooth is not open", __func__);
        return true;
    }
    uint8_t packet[512] = {0x01, 0x2d, 0xfc, 0x01, 0x01};
    SendInternalCommand(packet, sizeof(packet));
    return true;
}

// MT6833 runs MediaTek's "after 6893" script. Its three coexistence commands
// are skipped on MT6833, so they are left out.
using Step = bool (*)(const NvramRecord&);
constexpr Step kMt6833Script[] = {
        SetLocalBdAddr, SetRadio, SetRadioTotal, SetTxPowerOffset, SetSleepTimeout,
        Reset,          SetPip,   SetSspDebugMode, DynamicAdjustTxPower,
};

// "VENDOR_CMD: <opcode low> <opcode high> <length> <parameters...>", in hex.
void SendConfigCommands() {
    std::ifstream file(kConfigFile);
    if (!file) {
        ALOGW("Can't open %s", kConfigFile);
        return;
    }
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;
        size_t colon = line.find(':');
        if (colon == std::string::npos || line.compare(0, colon, "VENDOR_CMD") != 0) continue;

        std::istringstream fields(line.substr(colon + 1));
        std::vector<uint8_t> bytes;
        std::string field;
        bool bad_byte = false;
        while (fields >> field) {
            char* end = nullptr;
            errno = 0;
            long byte = strtol(field.c_str(), &end, 16);
            if (errno != 0 || *end != '\0' || byte < 0 || byte > 0xff) {
                bad_byte = true;
                break;
            }
            bytes.push_back(static_cast<uint8_t>(byte));
        }
        if (bad_byte || bytes.size() < 3 || bytes[2] != bytes.size() - 3) {
            ALOGE("Bad command in %s: %s", kConfigFile, line.c_str());
            continue;
        }
        uint16_t opcode = bytes[0] | (bytes[1] << 8);
        if (!Command(opcode, bytes.data() + 3, bytes[2])) break;
    }
}

void Finish(bt_vendor_op_result_t result) {
    Setup& s = setup();
    {
        // Stopped by cleanup(): the HAL is closing and expects no callback.
        std::lock_guard<std::mutex> guard(s.lock);
        if (s.state == State::kExit) return;
    }
    ALOGI("Firmware setup %s", result == BT_VND_OP_RESULT_SUCCESS ? "done" : "failed");
    const bt_vendor_callbacks_t* cb = callbacks();
    if (cb != nullptr && cb->fwcfg_cb != nullptr) cb->fwcfg_cb(result);
}

void* Run(void*) {
    Setup& s = setup();
    if (!s.supported) {
        Finish(BT_VND_OP_RESULT_FAIL);
        return nullptr;
    }
    for (Step step : kMt6833Script) {
        if (!step(s.nvram)) {
            Finish(BT_VND_OP_RESULT_FAIL);
            return nullptr;
        }
    }
    SendConfigCommands();
    Finish(BT_VND_OP_RESULT_SUCCESS);
    return nullptr;
}

}  // namespace

int ConfigureFirmware() {
    StopFirmwareSetup();
    Setup& s = setup();

    ChipIds ids = WaitForConnsys();
    s.supported = ids.chip == kMt6833;
    if (s.supported) {
        std::optional<NvramRecord> nv = ReadNvram();
        if (!nv) ALOGW("Using the default NVRAM record for A-die %04x", ids.adie);
        s.nvram = nv ? *nv : DefaultNvram(ids);
        const BdAddr& local = context().local_addr;
        if (local != BdAddr{}) std::copy(local.begin(), local.end(), s.nvram.begin() + nv::kAddr);
    } else {
        ALOGE("Unsupported chip %04x", ids.chip);
    }

    s.state = State::kIdle;
    if (pthread_create(&s.thread, nullptr, Run, nullptr) != 0) {
        ALOGE("Can't start the firmware setup thread");
        Finish(BT_VND_OP_RESULT_FAIL);
        return -1;
    }
    s.running = true;
    return 0;
}

void StopFirmwareSetup() {
    Setup& s = setup();
    if (!s.running) return;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        s.state = State::kExit;
        s.cv.notify_all();
    }
    pthread_join(s.thread, nullptr);
    s.running = false;
}

}  // namespace mtk_bt
