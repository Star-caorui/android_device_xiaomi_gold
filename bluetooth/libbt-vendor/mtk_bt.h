/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "bt_vendor_lib.h"

namespace mtk_bt {

// Operations MediaTek adds after BT_VND_OP_SET_FW_ASSERT.
constexpr int kOpSetBtHost = 13;
constexpr int kOpSetFinderEids = 14;
constexpr int kOpSetFinderMode = 15;

constexpr size_t kBdAddrLen = 6;
using BdAddr = std::array<uint8_t, kBdAddrLen>;

// The address MT6833 ships in its default record. A record that still holds
// it, or an all-zero address, was never given a real one.
constexpr BdAddr kMt6833DefaultAddr = {0x00, 0x00, 0x46, 0x00, 0x00, 0x01};

// ap_nvram_btradio_struct, as libnvram stores it.
constexpr size_t kNvramSize = 5132;
using NvramRecord = std::array<uint8_t, kNvramSize>;

namespace nv {
constexpr size_t kAddr = 0x000;
constexpr size_t kRadio = 0x00c;              // 6 bytes
constexpr size_t kSleep = 0x012;              // 7 bytes
constexpr size_t kRadioExt = 0x024;           // 2 bytes
constexpr size_t kPip = 0x033;                // 2 bytes
constexpr size_t kTxPwrChComp = 0x058;        // 48 bytes main antenna, then 48 bytes aux
constexpr size_t kRadioTotal = 0x0b8;         // 254 bytes
}  // namespace nv

// State shared by the interface, the UART and the firmware setup.
struct Context {
    const bt_vendor_callbacks_t* callbacks = nullptr;
    BdAddr local_addr{};  // From init(); all zero when the HAL has none.
    int fd = -1;          // /dev/stpbt
};

Context& context();

// uart.cpp
int OpenUart();
void CloseUart(bool keep_finder_mode);
int SetBtHostDebug(void* param);
int SetFinderMode(uint8_t mode);
int SetFinderEids(const uint8_t* param);
int SendInternalCommand(const uint8_t* packet, size_t len);

// nvram.cpp
struct ChipIds {
    uint32_t chip = 0;
    uint32_t adie = 0;
};
ChipIds WaitForConnsys();
std::optional<NvramRecord> ReadNvram();
NvramRecord DefaultNvram(const ChipIds& ids);
void WriteNvramAddress(const NvramRecord& record);

// firmware.cpp
int ConfigureFirmware();
void StopFirmwareSetup();

}  // namespace mtk_bt
