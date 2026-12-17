/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "mtk_bt_vendor"

#include <dlfcn.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <initializer_list>
#include <utility>

#include <cutils/properties.h>
#include <log/log.h>

#include "mtk_bt.h"

namespace mtk_bt {

namespace {

// libnvram is a prebuilt in the vendor namespace; it is loaded at run time.
struct F_ID {
    int iFileDesc;
    int ifile_lid;
    bool bIsRead;
};
using GetFileDescFn = F_ID (*)(int file_lid, int* rec_size, int* rec_num, bool is_read);
using CloseFileDescFn = bool (*)(F_ID id);

struct Nvram {
    GetFileDescFn get_file_desc = nullptr;
    CloseFileDescFn close_file_desc = nullptr;
};

const Nvram* LoadNvram() {
    static const Nvram nvram = [] {
        Nvram n;
        void* handle = dlopen("libnvram.so", RTLD_NOW);
        if (handle == nullptr) {
            ALOGE("Can't load libnvram.so: %s", dlerror());
            return n;
        }
        n.get_file_desc = reinterpret_cast<GetFileDescFn>(dlsym(handle, "NVM_GetFileDesc"));
        n.close_file_desc = reinterpret_cast<CloseFileDescFn>(dlsym(handle, "NVM_CloseFileDesc"));
        if (n.get_file_desc == nullptr || n.close_file_desc == nullptr) {
            ALOGE("libnvram.so lacks the file functions");
            n = {};
        }
        return n;
    }();
    return nvram.get_file_desc != nullptr ? &nvram : nullptr;
}

constexpr int kBtNvramLid = 1;

constexpr char kDriverReadyProp[] = "vendor.connsys.driver.ready";
constexpr char kChipIdProp[] = "persist.vendor.connsys.chipid";
constexpr char kBtAdieIdProp[] = "vendor.connsys.bt.adie.chipid";
constexpr char kAdieIdProp[] = "vendor.connsys.adie.chipid";
constexpr char kNvramReadyProp[] = "vendor.service.nvram_init";

constexpr int kDriverReadyTries = 100;
constexpr int kNvramReadyTries = 10;
constexpr useconds_t kPollDelayUs = 500 * 1000;

bool WaitForProperty(const char* name, const char* value, int tries, int* retries) {
    char buf[PROPERTY_VALUE_MAX];
    for (*retries = 0; *retries < tries; ++*retries) {
        if (property_get(name, buf, nullptr) > 0 && strcmp(buf, value) == 0) return true;
        usleep(kPollDelayUs);
    }
    return false;
}

uint32_t HexProperty(const char* name) {
    char buf[PROPERTY_VALUE_MAX];
    property_get(name, buf, "");
    return static_cast<uint32_t>(strtoul(buf, nullptr, 16));
}

bool ReadFully(int fd, uint8_t* data, size_t size, size_t* total_read, int* out_err) {
    *total_read = 0;
    *out_err = 0;
    while (*total_read < size) {
        ssize_t n = read(fd, data + *total_read, size - *total_read);
        if (n < 0) {
            if (errno == EINTR) continue;
            *out_err = errno;
            return false;
        }
        if (n == 0) return false;
        *total_read += static_cast<size_t>(n);
    }
    return true;
}

bool WriteFully(int fd, const uint8_t* data, size_t size, int* out_err) {
    size_t written = 0;
    *out_err = 0;
    while (written < size) {
        ssize_t n = write(fd, data + written, size - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            *out_err = errno;
            return false;
        }
        if (n == 0) {
            *out_err = EIO;
            return false;
        }
        written += static_cast<size_t>(n);
    }
    return true;
}

// Opens the Bluetooth record and checks it is the one record of the expected size.
bool OpenRecord(const Nvram& nvram, bool read, F_ID* id) {
    int size = 0, num = 0;
    *id = nvram.get_file_desc(kBtNvramLid, &size, &num, read);
    if (id->iFileDesc < 0) {
        int err = errno;
        ALOGE("Can't open the Bluetooth NVRAM record: %s (%d)", strerror(err), err);
        return false;
    }
    if (num != 1 || size != static_cast<int>(kNvramSize)) {
        ALOGE("Unexpected NVRAM record: %d of %d bytes, want 1 of %zu", num, size, kNvramSize);
        nvram.close_file_desc(*id);
        return false;
    }
    return true;
}

// MT6833 defaults: the bytes that are not zero.
using Defaults = std::initializer_list<std::pair<uint16_t, uint8_t>>;

// Starts with the chip's default address, kMt6833DefaultAddr.
const Defaults kMt6833Common = {
        {0x02, 0x46}, {0x05, 0x01}, {0x06, 0x60}, {0x08, 0x23}, {0x09, 0x10},
        {0x12, 0x03}, {0x13, 0x04}, {0x19, 0x80}, {0xb8, 0xff},
};
const Defaults kMt6833Mt6631 = {{0x0c, 0x07}, {0x10, 0x05}, {0x11, 0x07}};
const Defaults kMt6833OtherAdie = {{0x0c, 0x08}, {0x10, 0x06}, {0x11, 0x09}};
constexpr uint8_t kMt6833OtherAdieTxPwr[16] = {0xf2, 0xf3, 0xf3, 0xf2, 0xf2, 0xf2, 0xf2, 0xf3,
                                               0xf3, 0xf3, 0xf2, 0xf2, 0xf2, 0xf2, 0xf2, 0xf3};

void Apply(NvramRecord& record, const Defaults& defaults) {
    for (const auto& [offset, value] : defaults) record[offset] = value;
}

}  // namespace

ChipIds WaitForConnsys() {
    ChipIds ids;
    int retries;
    if (!WaitForProperty(kDriverReadyProp, "yes", kDriverReadyTries, &retries)) {
        ALOGE("Connsys driver not ready after %d tries", retries);
        return ids;
    }
    ids.chip = HexProperty(kChipIdProp);
    char buf[PROPERTY_VALUE_MAX];
    ids.adie = HexProperty(property_get(kBtAdieIdProp, buf, nullptr) > 0 ? kBtAdieIdProp
                                                                         : kAdieIdProp);
    ALOGI("Connsys ready after %d retries: chip %04x, A-die %04x", retries, ids.chip, ids.adie);
    return ids;
}

std::optional<NvramRecord> ReadNvram() {
    int retries;
    if (!WaitForProperty(kNvramReadyProp, "Ready", kNvramReadyTries, &retries)) {
        ALOGE("NVRAM not ready after %d tries", retries);
        return std::nullopt;
    }

    const Nvram* nvram = LoadNvram();
    F_ID id;
    if (nvram == nullptr || !OpenRecord(*nvram, true, &id)) return std::nullopt;
    NvramRecord record{};
    size_t len = 0;
    int err = 0;
    bool ok = ReadFully(id.iFileDesc, record.data(), record.size(), &len, &err);
    nvram->close_file_desc(id);
    if (!ok) {
        if (err != 0) {
            ALOGE("Can't read the Bluetooth NVRAM record: %s (%d)", strerror(err), err);
        } else {
            ALOGE("Short read from the Bluetooth NVRAM record: %zu of %zu bytes", len,
                  record.size());
        }
        return std::nullopt;
    }
    if (std::all_of(record.begin(), record.end(), [](uint8_t b) { return b == 0; })) {
        ALOGE("The Bluetooth NVRAM record is all zero");
        return std::nullopt;
    }
    return record;
}

NvramRecord DefaultNvram(const ChipIds& ids) {
    NvramRecord record{};
    Apply(record, kMt6833Common);
    if (ids.adie == 0x6631) {
        Apply(record, kMt6833Mt6631);
    } else {
        Apply(record, kMt6833OtherAdie);
        memcpy(&record[nv::kTxPwrChComp], kMt6833OtherAdieTxPwr, sizeof(kMt6833OtherAdieTxPwr));
        memset(&record[nv::kTxPwrChComp + 16], 0xfb, 16);
    }
    return record;
}

void WriteNvramAddress(const NvramRecord& record) {
    const Nvram* nvram = LoadNvram();
    F_ID id;
    if (nvram == nullptr || !OpenRecord(*nvram, false, &id)) return;
    int err = 0;
    if (lseek(id.iFileDesc, 0, SEEK_SET) < 0) {
        err = errno;
        ALOGE("Can't seek the Bluetooth NVRAM record: %s (%d)", strerror(err), err);
    } else if (!WriteFully(id.iFileDesc, &record[nv::kAddr], kBdAddrLen, &err)) {
        ALOGE("Can't write the Bluetooth NVRAM record: %s (%d)", strerror(err), err);
    }
    nvram->close_file_desc(id);
}

}  // namespace mtk_bt
