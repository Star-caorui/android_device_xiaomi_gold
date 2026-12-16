//
// SPDX-FileCopyrightText: 2026 The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
//

#define LOG_TAG "batterysecret"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#include <fcntl.h>
#include <linux/netlink.h>
#include <log/log.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <poll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

constexpr const char* kWakeLockPath = "/sys/power/wake_lock";
constexpr const char* kWakeUnlockPath = "/sys/power/wake_unlock";
constexpr const char* kWakeLockName = "batterysecret";

constexpr const char* kUsbRealTypePath = "/sys/class/power_supply/usb/real_type";
constexpr const char* kUsbOnlinePath = "/sys/class/power_supply/usb/online";

constexpr const char* kPdRequestVdmCmdPath =
        "/sys/class/Charging_Adapter/pd_adapter/request_vdm_cmd";
constexpr const char* kPdCurrentStatePath =
        "/sys/class/Charging_Adapter/pd_adapter/current_state";
constexpr const char* kPdAdapterIdPath =
        "/sys/class/Charging_Adapter/pd_adapter/adapter_id";
constexpr const char* kPdAdapterSvidPath =
        "/sys/class/Charging_Adapter/pd_adapter/adapter_svid";
constexpr const char* kPdVerifyProcessPath =
        "/sys/class/Charging_Adapter/pd_adapter/verify_process";
constexpr const char* kPdVerifiedPath =
        "/sys/class/Charging_Adapter/pd_adapter/usbpd_verifed";
constexpr const char* kPdPdo2Path =
        "/sys/class/Charging_Adapter/pd_adapter/pdo2";

constexpr const char* kTypecDataRolePath =
        "/sys/devices/platform/rt-pd-manager/typec/port0/data_role";

constexpr uint32_t kXiaomiSvid = 0x2717;
constexpr size_t kKeyPairCount = 10;
constexpr size_t kSeedSize = 16;
constexpr size_t kChallengeSize = 16;
constexpr size_t kAdapterIdSize = 4;
constexpr size_t kDigestCompareSize = 16;
constexpr size_t kKeySize = 32;

// USB-PD UVDM command IDs matching drivers/power/supply/adapter_class.h.
enum UvdmCmd : int {
    kUvdmDisconnect = 0,
    kUvdmChargerVersion = 1,
    kUvdmChargerVoltage = 2,
    kUvdmChargerTemp = 3,
    kUvdmSessionSeed = 4,
    kUvdmAuthentication = 5,
    kUvdmVerified = 6,
    kUvdmRemoveCompensation = 7,
};

struct VdmStep {
    int cmd;
    int max_polls;
};

constexpr std::array<VdmStep, 7> kVdmSequence = {{
        {kUvdmChargerVersion, 5},
        {kUvdmChargerVoltage, 5},
        {kUvdmChargerTemp, 5},
        {kUvdmSessionSeed, 500},
        {kUvdmAuthentication, 500},
        {kUvdmVerified, 5},
        {kUvdmRemoveCompensation, 5},
}};

constexpr std::array<std::array<uint8_t, kSeedSize>, kKeyPairCount> kSeeds = {{
        {{0xd6, 0xe9, 0x77, 0x05, 0x06, 0xc7, 0xf5, 0xf4,
          0xdf, 0x7a, 0x40, 0x00, 0x8c, 0x74, 0x67, 0xb8}},
        {{0x09, 0x60, 0x4e, 0xb9, 0xad, 0x37, 0xe1, 0x7b,
          0xd6, 0xb2, 0xa4, 0xf2, 0xa3, 0x51, 0x59, 0x84}},
        {{0xf6, 0x29, 0x5c, 0xe3, 0xbd, 0xe8, 0x67, 0x8c,
          0x9f, 0xfe, 0xab, 0x61, 0x60, 0x98, 0xab, 0xa0}},
        {{0xae, 0x0c, 0x8e, 0xe9, 0xb0, 0x5b, 0xa2, 0x33,
          0x79, 0x9b, 0xad, 0xcb, 0x9f, 0xa2, 0x2b, 0x41}},
        {{0x56, 0xb7, 0x47, 0x0c, 0x9d, 0x6f, 0x22, 0xca,
          0x00, 0x3e, 0x40, 0x32, 0x6f, 0xa7, 0x7e, 0xb5}},
        {{0x60, 0x19, 0xb4, 0x57, 0xcd, 0x77, 0xfd, 0x5f,
          0xed, 0xff, 0xdc, 0x3d, 0x0e, 0xd0, 0x61, 0x06}},
        {{0x09, 0xe4, 0x7c, 0x32, 0x76, 0x0f, 0xb2, 0xfa,
          0xcf, 0xc5, 0x84, 0x3d, 0xf0, 0x71, 0x64, 0x65}},
        {{0xa6, 0x01, 0x93, 0x4c, 0x14, 0x03, 0xbf, 0xd9,
          0x55, 0xeb, 0xd7, 0x7f, 0x50, 0x9b, 0xa1, 0x7f}},
        {{0x3e, 0x02, 0xb4, 0x4e, 0x19, 0xdc, 0x24, 0xf4,
          0x38, 0xe6, 0x2f, 0x02, 0x6a, 0xde, 0x4a, 0xa7}},
        {{0x34, 0x3d, 0x6b, 0x41, 0xb9, 0x00, 0xbe, 0xb4,
          0xc8, 0xbf, 0x0e, 0x8f, 0xa7, 0xdf, 0x8c, 0x13}},
}};

constexpr std::array<std::array<uint8_t, kKeySize>, kKeyPairCount> kKeys = {{
        {{0x5c, 0x4d, 0x41, 0x79, 0xda, 0x15, 0x01, 0xed,
          0x11, 0x74, 0x74, 0x92, 0xe2, 0x60, 0x83, 0xd9,
          0x6b, 0x8f, 0xbc, 0x73, 0xc8, 0x2e, 0x7b, 0xdf,
          0x5d, 0x32, 0x55, 0xc2, 0xa0, 0x36, 0xa1, 0xdc}},
        {{0x45, 0x54, 0xea, 0x90, 0x7f, 0xc3, 0x25, 0x0d,
          0x20, 0x78, 0xbd, 0x62, 0x77, 0xd6, 0xcf, 0x0c,
          0xb8, 0x23, 0xe6, 0x22, 0x58, 0xd0, 0x87, 0x37,
          0x8a, 0xf2, 0x9c, 0x46, 0x6b, 0x10, 0x10, 0x26}},
        {{0x83, 0xd3, 0x06, 0x25, 0xcb, 0x0f, 0x7c, 0xe6,
          0xd4, 0x96, 0x49, 0xff, 0x4c, 0xfc, 0xf9, 0xce,
          0xbe, 0x62, 0x46, 0x9b, 0x57, 0xe3, 0x1b, 0xa6,
          0x2d, 0x01, 0xde, 0x28, 0x10, 0xff, 0x62, 0x1a}},
        {{0xa1, 0x44, 0x73, 0x05, 0x16, 0x6b, 0x4a, 0x78,
          0x6d, 0xf5, 0xdd, 0xd7, 0x07, 0xa8, 0x36, 0x0a,
          0x73, 0x28, 0xce, 0xd7, 0x03, 0x84, 0x87, 0x60,
          0x7f, 0xa2, 0x11, 0x28, 0xa1, 0x5d, 0x18, 0x64}},
        {{0xe4, 0xfb, 0x00, 0xaf, 0xd1, 0x51, 0x86, 0xaf,
          0x1a, 0x44, 0x50, 0x20, 0x05, 0xd3, 0xd1, 0xb0,
          0xb1, 0xe9, 0xd1, 0xa6, 0x36, 0xa5, 0x1c, 0x26,
          0x34, 0x94, 0x22, 0xe7, 0xdb, 0xad, 0xc2, 0x73}},
        {{0x46, 0xb8, 0xca, 0xe9, 0xa4, 0x6a, 0x32, 0x54,
          0xee, 0x55, 0x12, 0x82, 0xcf, 0x07, 0xb7, 0xbb,
          0x6b, 0x2e, 0xf1, 0x2b, 0xf6, 0x15, 0x46, 0x3c,
          0x23, 0x9b, 0xb6, 0x3b, 0x98, 0x4e, 0x42, 0xa9}},
        {{0xea, 0xf4, 0x5b, 0x6f, 0xf3, 0xcc, 0xce, 0x76,
          0x9e, 0x82, 0xbd, 0x0b, 0x00, 0x7b, 0x69, 0xc4,
          0x06, 0xa6, 0x6b, 0x98, 0xf4, 0x27, 0xa2, 0xbb,
          0xe4, 0x55, 0xd1, 0xff, 0xcb, 0x1e, 0xcd, 0xcc}},
        {{0xe7, 0x87, 0xdb, 0x56, 0x8b, 0x7d, 0x70, 0x4d,
          0x29, 0xcc, 0x50, 0xa2, 0xbb, 0x1e, 0x97, 0x1f,
          0x6f, 0x1f, 0xd7, 0xfe, 0x96, 0x04, 0xde, 0xb4,
          0xd4, 0xa1, 0xa7, 0xa7, 0x2c, 0x63, 0xff, 0x42}},
        {{0xb5, 0xf7, 0x04, 0xa7, 0x5d, 0x0d, 0xb5, 0x4a,
          0x0b, 0x5e, 0x73, 0x17, 0x79, 0x94, 0x9b, 0x32,
          0x11, 0x05, 0xad, 0xc9, 0xd5, 0xc0, 0x85, 0x8c,
          0x50, 0xef, 0xc9, 0xbf, 0x92, 0x89, 0x2c, 0xf4}},
        {{0xdf, 0x47, 0xcc, 0x32, 0x49, 0x83, 0x3b, 0xde,
          0xfe, 0xb4, 0xa0, 0x4a, 0x25, 0x74, 0x89, 0xfc,
          0x75, 0x00, 0xd8, 0x27, 0xb2, 0xb6, 0x6b, 0x26,
          0x89, 0xbd, 0xed, 0x7f, 0xfe, 0x49, 0x46, 0x5e}},
}};

volatile sig_atomic_t g_running = 1;

void HandleSignal(int /*signo*/) {
    g_running = 0;
}

class UniqueFd {
  public:
    UniqueFd() = default;
    explicit UniqueFd(int fd) : fd_(fd) {}
    ~UniqueFd() { Reset(); }

    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    UniqueFd(UniqueFd&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    UniqueFd& operator=(UniqueFd&& other) noexcept {
        if (this != &other) {
            Reset(other.fd_);
            other.fd_ = -1;
        }
        return *this;
    }

    int get() const { return fd_; }
    bool ok() const { return fd_ >= 0; }

    void Reset(int new_fd = -1) {
        if (fd_ >= 0) {
            close(fd_);
        }
        fd_ = new_fd;
    }

  private:
    int fd_ = -1;
};

bool WriteSysfs(const char* path, std::string_view value) {
    UniqueFd fd(open(path, O_WRONLY | O_CLOEXEC));
    if (!fd.ok()) {
        ALOGE("Unable to open '%s' for write: %s", path, strerror(errno));
        return false;
    }
    ssize_t n = TEMP_FAILURE_RETRY(write(fd.get(), value.data(), value.size()));
    if (n < 0 || static_cast<size_t>(n) != value.size()) {
        ALOGE("Unable to write '%s': %s", path, strerror(errno));
        return false;
    }
    return true;
}

bool ReadFromFdStart(int fd, std::string* out) {
    if (lseek(fd, 0, SEEK_SET) < 0) {
        return false;
    }
    char buf[128];
    ssize_t n = TEMP_FAILURE_RETRY(read(fd, buf, sizeof(buf) - 1));
    if (n < 0) {
        return false;
    }
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }
    out->assign(buf, static_cast<size_t>(n));
    return true;
}

bool ReadSysfs(const char* path, std::string* out) {
    UniqueFd fd(open(path, O_RDONLY | O_CLOEXEC));
    if (!fd.ok()) {
        ALOGE("Unable to open '%s' for read: %s", path, strerror(errno));
        return false;
    }
    if (!ReadFromFdStart(fd.get(), out)) {
        ALOGE("Unable to read '%s': %s", path, strerror(errno));
        return false;
    }
    return true;
}

class ScopedWakeLock {
  public:
    ScopedWakeLock() { locked_ = WriteSysfs(kWakeLockPath, kWakeLockName); }
    ~ScopedWakeLock() {
        if (locked_) {
            WriteSysfs(kWakeUnlockPath, kWakeLockName);
        }
    }

    ScopedWakeLock(const ScopedWakeLock&) = delete;
    ScopedWakeLock& operator=(const ScopedWakeLock&) = delete;

  private:
    bool locked_ = false;
};

bool GetRandomBytes(uint8_t* dst, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        ssize_t n = TEMP_FAILURE_RETRY(getrandom(dst + offset, len - offset, 0));
        if (n <= 0) {
            ALOGE("getrandom failed: %s", strerror(errno));
            return false;
        }
        offset += static_cast<size_t>(n);
    }
    return true;
}

size_t PickRandomSeedIndex() {
    uint8_t byte = 0;
    // 250 is the largest multiple of 10 <= 256; reject >= 250 to avoid modulo bias.
    do {
        if (!GetRandomBytes(&byte, 1)) {
            return 0;
        }
    } while (byte >= 250);
    return byte % kKeyPairCount;
}

std::string BytesToHex(const uint8_t* data, size_t len) {
    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHexDigits[(data[i] >> 4) & 0x0f];
        out[i * 2 + 1] = kHexDigits[data[i] & 0x0f];
    }
    return out;
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool HexToBytes(std::string_view hex, uint8_t* out, size_t out_len) {
    if (hex.size() < out_len * 2) {
        return false;
    }
    for (size_t i = 0; i < out_len; ++i) {
        int hi = HexVal(hex[i * 2]);
        int lo = HexVal(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool IsUsbPdType(std::string_view real_type) {
    return real_type == "USB_PD" || real_type == "USB_PD_PPS";
}

bool IsUsbPdCurrentlyActive() {
    std::string real_type;
    if (!ReadSysfs(kUsbRealTypePath, &real_type)) {
        return false;
    }
    return IsUsbPdType(real_type);
}

bool IsHostDataRole(std::string_view role_str) {
    return role_str.find("[host]") != std::string_view::npos ||
           role_str.rfind("host", 0) == 0;
}

bool IsConnectedToPhoneOrSinglePdo() {
    std::string pdo2;
    if (!ReadSysfs(kPdPdo2Path, &pdo2)) {
        return false;
    }
    if (pdo2.rfind("00000000", 0) == 0) {
        ALOGI("Single-PDO partner (pdo2=%s), skipping PD authentication", pdo2.c_str());
        return true;
    }
    return false;
}

bool ReadAdapterSvid(uint32_t* svid_out) {
    std::string svid_str;
    if (!ReadSysfs(kPdAdapterSvidPath, &svid_str) || svid_str.empty()) {
        return false;
    }
    char* end = nullptr;
    unsigned long val = strtoul(svid_str.c_str(), &end, 16);
    if (end == svid_str.c_str()) {
        return false;
    }
    *svid_out = static_cast<uint32_t>(val & 0xffffu);
    return true;
}

bool CheckXiaomiSvidWithRetry() {
    constexpr int kMaxRetries = 10;
    for (int attempt = 0; attempt < kMaxRetries; ++attempt) {
        uint32_t svid = 0;
        if (ReadAdapterSvid(&svid) && svid == kXiaomiSvid) {
            return true;
        }
        ALOGI("Adapter SVID 0x%04x != 0x%04x (attempt %d/%d)",
              svid, kXiaomiSvid, attempt + 1, kMaxRetries);
        if (attempt + 1 < kMaxRetries) {
            usleep(25000);
        }
    }
    return false;
}

enum class DrSwapResult {
    kOk,
    kTransientNotReady,
    kFailed,
};

DrSwapResult TrySwitchDataRoleToHostOnce() {
    std::string state;
    if (!ReadSysfs(kPdCurrentStatePath, &state)) {
        return DrSwapResult::kFailed;
    }
    if (state == "UNKNOWN") {
        ALOGW("PD current_state is UNKNOWN, aborting DR_Swap");
        return DrSwapResult::kFailed;
    }
    if (state == "SRC_Ready") {
        ALOGI("PD current_state is SRC_Ready (source mode), skipping authentication");
        return DrSwapResult::kFailed;
    }
    if (state != "SNK_Ready") {
        ALOGI("PD state '%s' not yet SNK_Ready before DR_Swap", state.c_str());
        usleep(100000);
        return IsUsbPdCurrentlyActive() ? DrSwapResult::kTransientNotReady
                                        : DrSwapResult::kFailed;
    }

    UniqueFd fd(open(kTypecDataRolePath, O_RDWR | O_CLOEXEC));
    if (!fd.ok()) {
        ALOGE("Unable to open '%s': %s", kTypecDataRolePath, strerror(errno));
        return DrSwapResult::kFailed;
    }

    constexpr std::string_view kHostRole = "host";
    ssize_t n = TEMP_FAILURE_RETRY(write(fd.get(), kHostRole.data(), kHostRole.size()));
    if (n < 0 || static_cast<size_t>(n) != kHostRole.size()) {
        ALOGW("Unable to write 'host' to '%s': %s", kTypecDataRolePath, strerror(errno));
        return DrSwapResult::kFailed;
    }

    std::string role;
    for (int i = 0; i < 3; ++i) {
        if (ReadFromFdStart(fd.get(), &role) && IsHostDataRole(role)) {
            ALOGI("DR_Swap complete, data_role='%s'", role.c_str());
            return DrSwapResult::kOk;
        }
        usleep(10000);
    }

    ALOGW("DR_Swap wrote 'host' but data_role is '%s'", role.c_str());
    return IsHostDataRole(role) ? DrSwapResult::kOk : DrSwapResult::kFailed;
}

bool EnsureDataRoleHost() {
    constexpr int kMaxHardAttempts = 4;
    constexpr int kMaxTransientWaits = 30;  // Up to 3 s waiting for SNK_Ready.

    for (int attempt = 0; attempt < kMaxHardAttempts && g_running; ++attempt) {
        int transient_waits = 0;
        while (g_running) {
            DrSwapResult res = TrySwitchDataRoleToHostOnce();
            if (res == DrSwapResult::kOk) {
                return true;
            }
            if (res == DrSwapResult::kTransientNotReady &&
                ++transient_waits < kMaxTransientWaits) {
                continue;
            }
            break;
        }
    }
    return false;
}

bool VerifyPdDigest(std::string_view resp_hex, size_t seed_idx,
                    const std::array<uint8_t, kChallengeSize>& challenge) {
    uint8_t adapter_digest[kDigestCompareSize];
    if (!HexToBytes(resp_hex, adapter_digest, sizeof(adapter_digest))) {
        ALOGE("Malformed authentication digest from adapter: '%.*s'",
              static_cast<int>(resp_hex.size()), resp_hex.data());
        return false;
    }

    std::string adapter_id_hex;
    if (!ReadSysfs(kPdAdapterIdPath, &adapter_id_hex)) {
        return false;
    }

    uint8_t adapter_id_bytes[kAdapterIdSize];
    if (!HexToBytes(adapter_id_hex, adapter_id_bytes, sizeof(adapter_id_bytes))) {
        ALOGE("Malformed adapter_id '%s'", adapter_id_hex.c_str());
        return false;
    }

    uint8_t msg[kChallengeSize + kAdapterIdSize];
    memcpy(msg, challenge.data(), kChallengeSize);
    memcpy(msg + kChallengeSize, adapter_id_bytes, kAdapterIdSize);

    uint8_t expected_hmac[EVP_MAX_MD_SIZE];
    unsigned int expected_len = 0;
    if (HMAC(EVP_sha256(), kKeys[seed_idx].data(), kKeys[seed_idx].size(),
             msg, sizeof(msg), expected_hmac, &expected_len) == nullptr ||
        expected_len < kDigestCompareSize) {
        ALOGE("HMAC-SHA256 computation failed");
        return false;
    }

    if (CRYPTO_memcmp(adapter_digest, expected_hmac, kDigestCompareSize) != 0) {
        ALOGE("PD adapter digest verification failed");
        return false;
    }

    ALOGI("PD adapter digest verified (adapter_id=%s, key_idx=%zu)",
          adapter_id_hex.c_str(), seed_idx);
    return true;
}

enum class VdmStatus {
    kOk,
    kTimeout,
    kAbort,
};

bool ParseVdmLine(const std::string& line, int* cmd_out, std::string* payload_out) {
    size_t comma = line.find(',');
    char* end = nullptr;
    long val = strtol(line.c_str(), &end, 10);
    if (end == line.c_str()) {
        return false;
    }
    *cmd_out = static_cast<int>(val);
    if (comma != std::string::npos) {
        *payload_out = line.substr(comma + 1);
    } else {
        payload_out->clear();
    }
    return true;
}

class BatterySecretDaemon {
  public:
    int Run() {
        UniqueFd uevent_fd = OpenUeventSocket();
        if (!uevent_fd.ok()) {
            return 1;
        }

        {
            ScopedWakeLock wl;
            HandleChargerState();
        }

        std::array<char, 65536> buf{};
        while (g_running) {
            pollfd pfd{};
            pfd.fd = uevent_fd.get();
            pfd.events = POLLIN;

            int rc = poll(&pfd, 1, -1);
            if (rc < 0) {
                if (errno == EINTR) {
                    continue;
                }
                ALOGE("poll failed: %s", strerror(errno));
                return 1;
            }
            if ((pfd.revents & POLLIN) == 0) {
                continue;
            }

            ScopedWakeLock wl;
            ssize_t len = TEMP_FAILURE_RETRY(
                    recv(uevent_fd.get(), buf.data(), buf.size() - 1, 0));
            if (len < 0) {
                ALOGE("recv failed: %s", strerror(errno));
                continue;
            }
            buf[static_cast<size_t>(len)] = '\0';

            if (ShouldCheckUevent(buf.data(), static_cast<size_t>(len))) {
                HandleChargerState();
            }
        }

        ALOGI("Exiting cleanly");
        return 0;
    }

  private:
    static UniqueFd OpenUeventSocket() {
        UniqueFd fd(socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT));
        if (!fd.ok()) {
            ALOGE("Unable to create uevent socket: %s", strerror(errno));
            return {};
        }

        int rcvbuf = 64 * 1024;
        setsockopt(fd.get(), SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

        sockaddr_nl addr{};
        addr.nl_family = AF_NETLINK;
        addr.nl_pid = static_cast<uint32_t>(getpid());
        addr.nl_groups = 0xffffffffu;

        if (bind(fd.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
            ALOGE("Unable to bind uevent socket: %s", strerror(errno));
            return {};
        }
        return fd;
    }

    static bool ShouldCheckUevent(const char* msg, size_t len) {
        // Skip the initial action@devpath header string.
        size_t pos = strnlen(msg, len) + 1;
        while (pos < len) {
            std::string_view field(msg + pos);
            if (field.rfind("POWER_SUPPLY_NAME=usb", 0) == 0 ||
                field.rfind("DATA_ROLE=ufp", 0) == 0 ||
                field.rfind("POWER_SUPPLY_NAME=battery", 0) == 0) {
                return true;
            }
            pos += field.size() + 1;
        }
        return false;
    }

    void ResetSession() {
        auth_attempted_ = false;
        verified_ = false;
    }

    bool IsDisconnectedDuringSession() {
        std::string vdm_line;
        std::string online_str;
        if (!ReadSysfs(kPdRequestVdmCmdPath, &vdm_line) ||
            !ReadSysfs(kUsbOnlinePath, &online_str)) {
            return false;
        }
        int vdm_state = atoi(vdm_line.c_str());
        int online = atoi(online_str.c_str());
        return vdm_state == kUvdmDisconnect && online == 0;
    }

    VdmStatus ExecuteVdmStep(const VdmStep& step, size_t* seed_idx,
                             std::array<uint8_t, kChallengeSize>* challenge) {
        UniqueFd pre_fd(open(kPdRequestVdmCmdPath, O_RDWR | O_CLOEXEC));
        if (!pre_fd.ok()) {
            ALOGE("Unable to open '%s': %s", kPdRequestVdmCmdPath, strerror(errno));
            return VdmStatus::kAbort;
        }

        // Wait up to 3 reads (2 x 20 ms) if kernel UVDM state is still DISCONNECT (0).
        std::string cur_line;
        int cur_state = kUvdmDisconnect;
        for (int tries = 0; tries < 3; ++tries) {
            if (!ReadFromFdStart(pre_fd.get(), &cur_line)) {
                ALOGE("Unable to read '%s': %s", kPdRequestVdmCmdPath, strerror(errno));
                return VdmStatus::kAbort;
            }
            cur_state = atoi(cur_line.c_str());
            if (cur_state != kUvdmDisconnect) {
                break;
            }
            usleep(20000);
        }
        pre_fd.Reset();

        if (cur_state == kUvdmDisconnect) {
            ALOGW("UVDM state is disconnect before cmd %d", step.cmd);
            return VdmStatus::kAbort;
        }

        uint32_t svid = 0;
        if (!ReadAdapterSvid(&svid) || svid != kXiaomiSvid) {
            ALOGW("Adapter SVID 0x%04x invalid before cmd %d", svid, step.cmd);
            return VdmStatus::kAbort;
        }

        char cmd_buf[80];
        int cmd_len = 0;
        switch (step.cmd) {
            case kUvdmChargerVersion:
            case kUvdmChargerVoltage:
            case kUvdmChargerTemp:
                cmd_len = snprintf(cmd_buf, sizeof(cmd_buf), "%d,null", step.cmd);
                break;
            case kUvdmSessionSeed: {
                *seed_idx = PickRandomSeedIndex();
                std::string seed_hex =
                        BytesToHex(kSeeds[*seed_idx].data(), kSeeds[*seed_idx].size());
                cmd_len = snprintf(cmd_buf, sizeof(cmd_buf), "%d,%s",
                                   step.cmd, seed_hex.c_str());
                break;
            }
            case kUvdmAuthentication: {
                if (!GetRandomBytes(challenge->data(), challenge->size())) {
                    return VdmStatus::kAbort;
                }
                std::string challenge_hex =
                        BytesToHex(challenge->data(), challenge->size());
                cmd_len = snprintf(cmd_buf, sizeof(cmd_buf), "%d,%s",
                                   step.cmd, challenge_hex.c_str());
                break;
            }
            case kUvdmVerified:
            case kUvdmRemoveCompensation:
                cmd_len = snprintf(cmd_buf, sizeof(cmd_buf), "%d,0%d000000",
                                   step.cmd, verified_ ? 1 : 0);
                break;
            default:
                ALOGE("Unsupported UVDM cmd %d", step.cmd);
                return VdmStatus::kAbort;
        }

        if (cmd_len <= 0 || static_cast<size_t>(cmd_len) >= sizeof(cmd_buf)) {
            return VdmStatus::kAbort;
        }

        UniqueFd fd(open(kPdRequestVdmCmdPath, O_RDWR | O_CLOEXEC));
        if (!fd.ok()) {
            ALOGE("Unable to open '%s': %s", kPdRequestVdmCmdPath, strerror(errno));
            return VdmStatus::kAbort;
        }

        ssize_t written = TEMP_FAILURE_RETRY(
                write(fd.get(), cmd_buf, static_cast<size_t>(cmd_len)));
        if (written < 0 || written != cmd_len) {
            ALOGE("Unable to write cmd %d to '%s': %s",
                  step.cmd, kPdRequestVdmCmdPath, strerror(errno));
            return VdmStatus::kAbort;
        }

        int polls = step.max_polls > 0 ? step.max_polls : 1;
        int resp_cmd = -1;
        std::string resp_payload;
        for (int i = 0; i < polls && g_running; ++i) {
            std::string resp_line;
            if (!ReadFromFdStart(fd.get(), &resp_line)) {
                ALOGE("Unable to read response for cmd %d: %s",
                      step.cmd, strerror(errno));
                return VdmStatus::kAbort;
            }
            if (ParseVdmLine(resp_line, &resp_cmd, &resp_payload)) {
                if (resp_cmd == kUvdmDisconnect) {
                    ALOGW("Adapter disconnected while waiting for cmd %d (poll %d)",
                          step.cmd, i);
                    return VdmStatus::kAbort;
                }
                if (resp_cmd == step.cmd) {
                    if (step.cmd == kUvdmAuthentication) {
                        verified_ = VerifyPdDigest(resp_payload, *seed_idx, *challenge);
                    }
                    return VdmStatus::kOk;
                }
            }
            usleep(10000);
        }

        ALOGW("Timed out waiting for UVDM cmd %d (curr_state=%d, polls=%d)",
              step.cmd, resp_cmd, polls);
        return VdmStatus::kTimeout;
    }

    void FinalizeAttempt(bool mark_attempted) {
        WriteSysfs(kPdVerifyProcessPath, "0");
        WriteSysfs(kPdVerifiedPath, verified_ ? "1" : "0");
        auth_attempted_ = mark_attempted;
    }

    void HandleChargerState() {
        std::string real_type;
        if (!ReadSysfs(kUsbRealTypePath, &real_type)) {
            return;
        }

        if (!IsUsbPdType(real_type)) {
            if (auth_attempted_ || verified_) {
                ALOGI("Charger real_type='%s', resetting PD auth state", real_type.c_str());
            }
            ResetSession();
            return;
        }

        if (auth_attempted_) {
            if (IsDisconnectedDuringSession()) {
                ALOGI("PD session disconnected, clearing auth state");
                ResetSession();
            }
            return;
        }

        ALOGI("USB-PD detected (real_type='%s'), starting authentication check",
              real_type.c_str());
        verified_ = false;
        WriteSysfs(kPdVerifyProcessPath, "1");

        if (IsConnectedToPhoneOrSinglePdo() || !CheckXiaomiSvidWithRetry()) {
            FinalizeAttempt(IsUsbPdCurrentlyActive());
            return;
        }

        if (!EnsureDataRoleHost()) {
            ALOGW("Failed to switch Type-C data_role to host for UVDM");
            FinalizeAttempt(IsUsbPdCurrentlyActive());
            return;
        }

        size_t seed_idx = 0;
        std::array<uint8_t, kChallengeSize> challenge{};
        for (const VdmStep& step : kVdmSequence) {
            VdmStatus status = ExecuteVdmStep(step, &seed_idx, &challenge);
            if (status == VdmStatus::kAbort) {
                ALOGW("UVDM sequence aborted at cmd %d", step.cmd);
                verified_ = false;
                FinalizeAttempt(IsUsbPdCurrentlyActive());
                return;
            }
        }

        FinalizeAttempt(true);
        ALOGI("Xiaomi PD handshake completed: usbpd_verifed=%d", verified_ ? 1 : 0);
    }

    bool auth_attempted_ = false;
    bool verified_ = false;
};

}  // namespace

int main() {
    struct sigaction sa{};
    sa.sa_handler = HandleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);

    BatterySecretDaemon daemon;
    return daemon.Run();
}
