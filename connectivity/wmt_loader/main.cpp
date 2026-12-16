/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "wmt_loader"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>
#include <android-base/unique_fd.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

using android::base::GetProperty;
using android::base::ReadFdToString;
using android::base::ReadFully;
using android::base::SetProperty;
using android::base::StringPrintf;
using android::base::unique_fd;

namespace {

constexpr char kWmtDetectDev[] = "/dev/wmtdetect";
constexpr char kStpWmtDev[] = "/dev/stpwmt";
constexpr char kDefaultPatchDir[] = "/vendor/firmware";

constexpr char kChipIdProp[] = "persist.vendor.connsys.chipid";
constexpr char kAdieChipIdProp[] = "vendor.connsys.adie.chipid";
constexpr char kDriverReadyProp[] = "vendor.connsys.driver.ready";
constexpr char kForMetaReadyProp[] = "vendor.connsys.formeta.ready";
constexpr char kBtFwVerProp[] = "vendor.connsys.bt_fw_ver";
constexpr char kWifiFwVerProp[] = "persist.vendor.connsys.wifi_fw_ver";
constexpr char kMcuPatchVerProp[] = "persist.vendor.connsys.patch.version";

constexpr int kDeviceOpenRetryMs = 300;
constexpr int kPreReadyStpOpenTries = 10;  // 3 s cap before setting driver.ready as fallback

// As stock's wmt_loader: the SoC's chip id is asked for up to 20 times, half a second apart.
constexpr int kChipIdTries = 20;
constexpr int kChipIdRetryMs = 500;

// As stock's wmt_launcher: CONNSYS power-on is tried up to 20 times, 1 second apart.
constexpr int kPowerOnTries = 20;
constexpr int kPowerOnRetryMs = 1000;

// STP HIF and FM modes for CONNSYS SoCs.
constexpr int kStpModeBtif = 3;
constexpr int kStpModeSdio = 4;
constexpr int kFmModeComm = 2;

// connectivity/common/common_detect/wmt_detect.h in the kernel modules
constexpr unsigned kDetectIocMagic = 'w';
#define COMBO_IOCTL_SET_CHIP_ID _IOW(kDetectIocMagic, 1, int)
#define COMBO_IOCTL_GET_SOC_CHIP_ID _IOR(kDetectIocMagic, 3, int)
#define COMBO_IOCTL_DO_MODULE_INIT _IOR(kDetectIocMagic, 4, int)
#define COMBO_IOCTL_MODULE_CLEANUP _IOR(kDetectIocMagic, 5, int)
#define COMBO_IOCTL_GET_ADIE_CHIP_ID _IOR(kDetectIocMagic, 9, int)
#define COMBO_IOCTL_CONNSYS_SOC_HW_INIT _IOR(kDetectIocMagic, 10, int)

// connectivity/common/common_main/linux/wmt_dev.c in the kernel modules
constexpr unsigned kWmtIocMagic = 0xa0;
#define WMT_IOCTL_SET_STP_MODE _IOW(kWmtIocMagic, 5, int)
#define WMT_IOCTL_LPBK_POWER_CTRL _IOW(kWmtIocMagic, 7, int)
#define WMT_IOCTL_GET_CHIP_INFO _IOR(kWmtIocMagic, 12, int)
#define WMT_IOCTL_SET_LAUNCHER_KILL _IOW(kWmtIocMagic, 13, int)
#define WMT_IOCTL_WMT_QUERY_CHIPID _IOR(kWmtIocMagic, 22, int)
#define WMT_IOCTL_SET_ROM_PATCH_INFO _IOW(kWmtIocMagic, 31, char*)

struct WmtRomPatchInfo {
    uint32_t type;
    uint8_t address[4];
    char patch_name[256];
};
static_assert(sizeof(WmtRomPatchInfo) == 264);

#ifdef __LP64__
static_assert(WMT_IOCTL_SET_STP_MODE == 0x4004a005);
static_assert(WMT_IOCTL_LPBK_POWER_CTRL == 0x4004a007);
static_assert(WMT_IOCTL_GET_CHIP_INFO == 0x8004a00c);
static_assert(WMT_IOCTL_SET_LAUNCHER_KILL == 0x4004a00d);
static_assert(WMT_IOCTL_WMT_QUERY_CHIPID == 0x8004a016);
static_assert(WMT_IOCTL_SET_ROM_PATCH_INFO == 0x4008a01f);
#endif

struct Options {
    int stp_mode = kStpModeBtif;
    int fm_mode = kFmModeComm;
    int baud = 0;
    int pwr_on = 1;
    std::string patch_dir = kDefaultPatchDir;
};

volatile sig_atomic_t g_stop_signal = 0;
int g_signal_write_fd = -1;
std::atomic<bool> g_pwr_thread_done{false};

void OnStopSignal(int sig) {
    int saved_errno = errno;
    g_stop_signal = sig;
    if (g_signal_write_fd >= 0) {
        uint8_t byte = 1;
        (void)write(g_signal_write_fd, &byte, 1);
    }
    errno = saved_errno;
}

bool SetupSignals(unique_fd* read_end, unique_fd* write_end) {
    int pipe_fds[2] = {-1, -1};
    if (pipe2(pipe_fds, O_CLOEXEC | O_NONBLOCK) != 0) {
        PLOG(ERROR) << "pipe2 failed";
        return false;
    }
    read_end->reset(pipe_fds[0]);
    write_end->reset(pipe_fds[1]);
    g_signal_write_fd = write_end->get();

    struct sigaction sa_ign = {};
    sa_ign.sa_handler = SIG_IGN;
    sigemptyset(&sa_ign.sa_mask);
    for (int sig : {SIGPIPE, SIGCHLD, SIGHUP}) {
        if (sigaction(sig, &sa_ign, nullptr) != 0) {
            PLOG(ERROR) << "sigaction(SIG_IGN) failed for signal " << sig;
            return false;
        }
    }

    struct sigaction sa_stop = {};
    sa_stop.sa_handler = OnStopSignal;
    sigemptyset(&sa_stop.sa_mask);
    for (int sig : {SIGTERM, SIGINT}) {
        if (sigaction(sig, &sa_stop, nullptr) != 0) {
            PLOG(ERROR) << "sigaction failed for signal " << sig;
            return false;
        }
    }
    return true;
}

// Sleeps for timeout_ms unless a termination signal arrives via the self-pipe.
bool SleepOrStop(int signal_read_fd, int timeout_ms) {
    if (g_stop_signal != 0) return false;
    if (signal_read_fd < 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        return g_stop_signal == 0;
    }
    pollfd pfd = {
        .fd = signal_read_fd,
        .events = POLLIN,
        .revents = 0,
    };
    int ret = poll(&pfd, 1, timeout_ms);
    if (ret > 0 && (pfd.revents & POLLIN)) return false;
    return g_stop_signal == 0;
}

bool ParseIntArg(const char* str, int* out) {
    if (str == nullptr || *str == '\0') return false;
    char* end = nullptr;
    errno = 0;
    long val = strtol(str, &end, 0);
    if (errno != 0 || end == str || *end != '\0' || val < INT_MIN || val > INT_MAX) {
        return false;
    }
    *out = static_cast<int>(val);
    return true;
}

void LogUsage(const char* prog) {
    LOG(ERROR) << "Usage: " << prog << " [-p patch_dir] [-o 0|1] [-m 3|4] [-b baud]";
}

bool ParseOptions(int argc, char** argv, Options* opts) {
    int opt;
    while ((opt = getopt(argc, argv, "m:d:b:c:p:n:o:?")) != -1) {
        switch (opt) {
            case 'p':
                if (optarg == nullptr || optarg[0] == '\0') {
                    LogUsage(argv[0]);
                    return false;
                }
                opts->patch_dir = optarg;
                while (opts->patch_dir.size() > 1 && opts->patch_dir.back() == '/') {
                    opts->patch_dir.pop_back();
                }
                break;
            case 'o':
                if (!ParseIntArg(optarg, &opts->pwr_on)) {
                    LogUsage(argv[0]);
                    return false;
                }
                break;
            case 'm':
                if (!ParseIntArg(optarg, &opts->stp_mode) ||
                    (opts->stp_mode != kStpModeBtif && opts->stp_mode != kStpModeSdio)) {
                    LogUsage(argv[0]);
                    return false;
                }
                break;
            case 'b':
                if (!ParseIntArg(optarg, &opts->baud) || opts->baud < 0) {
                    LogUsage(argv[0]);
                    return false;
                }
                break;
            case 'd':
            case 'c':
                // Retained for CLI compatibility with stock wmt_launcher; unused on SoCs.
                break;
            case 'n':
            case '?':
            default:
                LogUsage(argv[0]);
                return false;
        }
    }
    return !opts->patch_dir.empty();
}

bool IsLauncherInvocation(const char* argv0) {
    if (argv0 == nullptr) return false;
    std::string_view name(argv0);
    if (size_t slash = name.rfind('/'); slash != std::string_view::npos) {
        name.remove_prefix(slash + 1);
    }
    return name == "wmt_launcher";
}

bool IsComboChip(int chip_id) {
    return chip_id == 0x6620 || chip_id == 0x6628 || chip_id == 0x6630 || chip_id == 0x6632;
}

int ParseHexChipId(const std::string& prop_val) {
    if (prop_val.empty()) return -1;
    char* end = nullptr;
    errno = 0;
    unsigned long val = strtoul(prop_val.c_str(), &end, 16);
    if (errno != 0 || end == prop_val.c_str() || val == 0 || val > INT_MAX) {
        return -1;
    }
    return static_cast<int>(val);
}

unique_fd OpenDetectDev(int signal_read_fd) {
    while (g_stop_signal == 0) {
        unique_fd fd(TEMP_FAILURE_RETRY(open(kWmtDetectDev, O_RDWR | O_NOCTTY | O_CLOEXEC)));
        if (fd.ok()) return fd;
        PLOG(WARNING) << "Can't open " << kWmtDetectDev;
        if (!SleepOrStop(signal_read_fd, kDeviceOpenRetryMs)) break;
    }
    return unique_fd();
}

int GetSocChipId(int detect_fd, int signal_read_fd) {
    int chip_id = ParseHexChipId(GetProperty(kChipIdProp, ""));
    if (chip_id > 0) return chip_id;

    for (int left = kChipIdTries - 1;; --left) {
        chip_id = ioctl(detect_fd, COMBO_IOCTL_GET_SOC_CHIP_ID, 0);
        if (chip_id > 0) {
            SetProperty(kChipIdProp, StringPrintf("0x%04x", chip_id));
            return chip_id;
        }
        if (left == 0) return chip_id;
        LOG(WARNING) << "Can't get the chip id (" << chip_id << "), " << left << " tries left";
        if (!SleepOrStop(signal_read_fd, kChipIdRetryMs)) return -1;
    }
}

bool InitDriver(int detect_fd, int signal_read_fd, int* out_chip_id) {
    if (int ret = ioctl(detect_fd, COMBO_IOCTL_CONNSYS_SOC_HW_INIT, 0); ret != 0) {
        LOG(ERROR) << "SoC hardware init failed: " << ret;
        return false;
    }

    int chip_id = GetSocChipId(detect_fd, signal_read_fd);
    if (chip_id <= 0) {
        if (g_stop_signal == 0) LOG(ERROR) << "Invalid chip id " << chip_id;
        return false;
    }
    LOG(INFO) << StringPrintf("Chip id 0x%04x", chip_id);

    ioctl(detect_fd, COMBO_IOCTL_SET_CHIP_ID, chip_id);

    if (int ret = ioctl(detect_fd, COMBO_IOCTL_MODULE_CLEANUP, chip_id); ret != 0) {
        LOG(ERROR) << "Module cleanup failed: " << ret;
        return false;
    }
    if (int ret = ioctl(detect_fd, COMBO_IOCTL_DO_MODULE_INIT, chip_id); ret != 0) {
        LOG(ERROR) << "Module init failed: " << ret;
        return false;
    }

    int adie_id = ioctl(detect_fd, COMBO_IOCTL_GET_ADIE_CHIP_ID, 0);
    if (adie_id == -1) {
        LOG(ERROR) << "Invalid A-die chip id";
        return false;
    }
    SetProperty(kAdieChipIdProp, StringPrintf("0x%04x", adie_id));
    *out_chip_id = chip_id;
    return true;
}

bool WaitForDriverReady(int signal_read_fd) {
    while (g_stop_signal == 0) {
        if (GetProperty(kDriverReadyProp, "") == "yes") return true;
        if (!SleepOrStop(signal_read_fd, kDeviceOpenRetryMs)) break;
    }
    return false;
}

int QueryChipIdFromWmt(int stpwmt_fd, int signal_read_fd) {
    while (g_stop_signal == 0) {
        int chip_id = ParseHexChipId(GetProperty(kChipIdProp, ""));
        if (chip_id > 0) return chip_id;

        chip_id = ioctl(stpwmt_fd, WMT_IOCTL_WMT_QUERY_CHIPID, 0);
        if (chip_id > 0) return chip_id;

        LOG(WARNING) << "Waiting for CONNSYS chip id (ioctl returned " << chip_id << ")";
        if (!SleepOrStop(signal_read_fd, kDeviceOpenRetryMs)) break;
    }
    return -1;
}

void PowerOnConnsys(int stpwmt_fd, int signal_read_fd, int pwr_arg) {
    int off_arg = (pwr_arg == 2) ? 3 : 0;
    for (int attempt = 1; attempt <= kPowerOnTries; ++attempt) {
        if (g_stop_signal != 0) return;
        if (ioctl(stpwmt_fd, WMT_IOCTL_LPBK_POWER_CTRL, pwr_arg) == 0) {
            LOG(INFO) << "CONNSYS power on succeeded";
            return;
        }
        int err = errno;
        (void)ioctl(stpwmt_fd, WMT_IOCTL_LPBK_POWER_CTRL, off_arg);
        LOG(WARNING) << StringPrintf("CONNSYS power on (%d) failed (%s), retry %d/%d", pwr_arg,
                                     strerror(err), attempt, kPowerOnTries);
        if (attempt < kPowerOnTries && !SleepOrStop(signal_read_fd, kPowerOnRetryMs)) {
            return;
        }
    }
    LOG(ERROR) << "CONNSYS power on failed after " << kPowerOnTries << " attempts";
}

const char* GetRomPatchPrefix(int chip_id) {
    switch (chip_id) {
        case 0x6779:
        case 0x6853:
        case 0x6873:
            return "soc2_0_ram";
        case 0x6781:
        case 0x6833:
        case 0x6855:
            return "soc2_2_ram";
        default:
            return "soc1_0_ram";
    }
}

const char* GetRomPatchSuffix(int chip_id, int adie_id) {
    bool is_6631 = (adie_id == 0x6631);
    bool is_6635 = (adie_id == 0x6635);

    switch (chip_id) {
        case 0x6833:
            return is_6631 ? "1_1" : (is_6635 ? "1a_1" : nullptr);
        case 0x6853:
            return is_6631 ? "3c_1" : (is_6635 ? "3d_1" : nullptr);
        case 0x6855:
            return is_6631 ? "1b_1" : (is_6635 ? "1c_1" : nullptr);
        case 0x6781:
            return is_6631 ? "2_1" : (is_6635 ? "2a_1" : nullptr);
        case 0x6779:
            return is_6631 ? "3a_1" : (is_6635 ? "3_1" : nullptr);
        default:
            return ".bin";
    }
}

void SetPropIfChanged(const char* key, std::string_view value) {
    std::string val_str(value);
    if (GetProperty(key, "") == val_str) return;
    if (!SetProperty(key, val_str)) {
        LOG(WARNING) << "Can't set " << key;
    }
}

std::string ExtractHeaderDateVer(const uint8_t* header) {
    const char* p = reinterpret_cast<const char*>(header);
    return std::string(p, strnlen(p, 15));
}

void UpdateBtFwVersion(int patch_fd, const std::string& name) {
    constexpr off_t kMaxBtFirmwareBytes = 1024 * 1024;
    struct stat st = {};
    if (fstat(patch_fd, &st) != 0 || st.st_size <= 0 || st.st_size > kMaxBtFirmwareBytes) {
        LOG(WARNING) << "Unexpected BT firmware size for " << name << ": " << st.st_size;
        return;
    }
    if (lseek(patch_fd, 0, SEEK_SET) < 0) {
        PLOG(WARNING) << "lseek failed for " << name;
        return;
    }

    std::string data;
    if (!ReadFdToString(patch_fd, &data)) {
        PLOG(WARNING) << "Can't read BT firmware " << name;
        return;
    }

    constexpr std::string_view kStartMarker = "BABEFACEBABEFACE";
    constexpr std::string_view kEndMarker = "DEADBEEFDEADBEEF";
    std::string_view view(data);
    size_t start = view.find(kStartMarker);
    if (start == std::string_view::npos) {
        LOG(WARNING) << "BT firmware start fingerprint not found in " << name;
        return;
    }
    size_t end = view.find(kEndMarker, start + kStartMarker.size());
    if (end == std::string_view::npos) {
        LOG(WARNING) << "BT firmware end fingerprint not found in " << name;
        return;
    }

    std::string_view region = view.substr(start, end - start);
    if (size_t nul = region.find('\0'); nul != std::string_view::npos) {
        region = region.substr(0, nul);
    }

    std::string_view ver;
    if (size_t pos = region.find("t-neptune"); pos != std::string_view::npos) {
        ver = region.substr(pos);
    } else if (region.find("= debug") != std::string_view::npos) {
        ver = view.substr(0, std::min<size_t>(14, view.size()));
        if (size_t nul = ver.find('\0'); nul != std::string_view::npos) {
            ver = ver.substr(0, nul);
        }
    } else {
        LOG(WARNING) << "BT firmware version tag not found in " << name;
        return;
    }

    if (size_t nl = ver.find_first_of("\r\n"); nl != std::string_view::npos) {
        ver = ver.substr(0, nl);
    }
    constexpr size_t kMaxPropValueLen = 91;
    if (ver.size() > kMaxPropValueLen) {
        ver = ver.substr(0, kMaxPropValueLen);
    }
    if (ver.empty()) return;

    LOG(INFO) << "BT firmware version: " << ver;
    SetPropIfChanged(kBtFwVerProp, ver);
}

int HandleSrhRomPatch(int stpwmt_fd, const std::string& patch_dir) {
    if (stpwmt_fd < 0) return -1;

    int chip_id = ioctl(stpwmt_fd, WMT_IOCTL_GET_CHIP_INFO, 0);
    if (chip_id <= 0) {
        LOG(ERROR) << "GET_CHIP_INFO(CHIPID) failed: " << chip_id;
        return -1;
    }

    const char* prefix = GetRomPatchPrefix(chip_id);
    std::string adie_prop = GetProperty(kAdieChipIdProp, "");
    int adie_id = ParseHexChipId(adie_prop);
    const char* suffix = GetRomPatchSuffix(chip_id, adie_id);
    if (suffix == nullptr) {
        LOG(ERROR) << StringPrintf("Unknown A-die chip id '%s' for SoC 0x%04x", adie_prop.c_str(),
                                   chip_id);
        return -10;
    }

    int fw_version = ioctl(stpwmt_fd, WMT_IOCTL_GET_CHIP_INFO, 2);
    if (fw_version < 0) {
        PLOG(ERROR) << "GET_CHIP_INFO(FWVER) failed";
        return -2;
    }

    LOG(INFO) << StringPrintf("Searching ROM patches in %s: prefix=%s suffix=%s fw_ver=0x%04x",
                              patch_dir.c_str(), prefix, suffix, fw_version);

    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(patch_dir.c_str()), closedir);
    if (!dir) {
        PLOG(ERROR) << "Can't open firmware directory " << patch_dir;
        return -3;
    }

    constexpr size_t kRomPatchHeaderBytes = 48;
    int last_err = 0;
    int registered_count = 0;

    while (dirent* ent = readdir(dir.get())) {
        std::string name(ent->d_name);
        if (name.rfind(prefix, 0) != 0 || name.find(suffix) == std::string::npos) {
            continue;
        }
        if (name.size() >= sizeof(WmtRomPatchInfo::patch_name)) {
            LOG(ERROR) << "Patch filename too long: " << name;
            return -7;
        }

        std::string full_path = patch_dir + "/" + name;
        unique_fd patch_fd(TEMP_FAILURE_RETRY(open(full_path.c_str(), O_RDONLY | O_CLOEXEC)));
        if (!patch_fd.ok()) {
            PLOG(ERROR) << "Can't open ROM patch " << full_path;
            last_err = -4;
            continue;
        }

        uint8_t header[kRomPatchHeaderBytes] = {};
        if (!ReadFully(patch_fd.get(), header, sizeof(header))) {
            PLOG(ERROR) << "Can't read 48-byte header from " << full_path;
            last_err = -4;
            continue;
        }

        uint16_t patch_ver = (static_cast<uint16_t>(header[0x16]) << 8) | header[0x17];
        if (header[0x17] != (fw_version & 0xff)) {
            LOG(WARNING) << StringPrintf("Skipping %s: patch ver 0x%04x != fw_ver 0x%04x",
                                         name.c_str(), patch_ver, fw_version);
            continue;
        }

        const uint8_t* info = &header[0x18];
        if (info[3] < 0x10 || info[7] > 5) {
            LOG(WARNING) << StringPrintf("Skipping %s: invalid addr[3]=0x%02x or type=%u",
                                         name.c_str(), info[3], info[7]);
            continue;
        }

        if (name.find("ram_bt") != std::string::npos) {
            UpdateBtFwVersion(patch_fd.get(), name);
        } else if (name.find("ram_wifi") != std::string::npos) {
            SetPropIfChanged(kWifiFwVerProp, ExtractHeaderDateVer(header));
        } else if (name.find("ram_mcu") != std::string::npos) {
            SetPropIfChanged(kMcuPatchVerProp, ExtractHeaderDateVer(header));
        }

        WmtRomPatchInfo patch_info = {};
        patch_info.type = info[7];
        patch_info.address[0] = 0x00;
        patch_info.address[1] = info[1];
        patch_info.address[2] = info[2];
        patch_info.address[3] = info[3];
        memcpy(patch_info.patch_name, name.data(), name.size());

        LOG(INFO) << StringPrintf("Registering ROM patch %s: type=%u addr=%02x%02x%02x%02x",
                                  patch_info.patch_name, patch_info.type, patch_info.address[0],
                                  patch_info.address[1], patch_info.address[2],
                                  patch_info.address[3]);

        if (ioctl(stpwmt_fd, WMT_IOCTL_SET_ROM_PATCH_INFO, &patch_info) != 0) {
            PLOG(ERROR) << "SET_ROM_PATCH_INFO failed for " << name;
            last_err = -6;
            continue;
        }
        ++registered_count;
    }

    if (last_err != 0) return last_err;
    if (registered_count == 0) {
        LOG(ERROR) << "No valid ROM patch matched in " << patch_dir << " (prefix=" << prefix
                   << ", suffix=" << suffix << ")";
        return -8;
    }
    return 0;
}

int RunCommandLoop(int stpwmt_fd, int signal_read_fd, const std::string& patch_dir) {
    pollfd fds[2] = {
        {.fd = stpwmt_fd, .events = POLLIN | POLLRDNORM, .revents = 0},
        {.fd = signal_read_fd, .events = POLLIN, .revents = 0},
    };

    while (g_stop_signal == 0) {
        fds[0].revents = 0;
        fds[1].revents = 0;

        int ret = poll(fds, 2, -1);
        if (g_stop_signal != 0 || (fds[1].revents & POLLIN)) {
            return 0;
        }
        if (ret < 0) {
            if (errno == EINTR) continue;
            PLOG(ERROR) << "poll on " << kStpWmtDev << " failed";
            return EXIT_FAILURE;
        }
        if (!(fds[0].revents & (POLLIN | POLLRDNORM))) {
            if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                LOG(ERROR) << "Unexpected poll revents 0x" << std::hex << fds[0].revents << " on "
                           << kStpWmtDev;
                return EXIT_FAILURE;
            }
            continue;
        }

        char cmd_buf[256] = {};
        ssize_t len = TEMP_FAILURE_RETRY(read(stpwmt_fd, cmd_buf, sizeof(cmd_buf) - 1));
        if (len <= 0) {
            LOG(WARNING) << "POLLIN on " << kStpWmtDev << " but read returned " << len;
            continue;
        }

        std::string_view cmd(cmd_buf, static_cast<size_t>(len));
        std::string resp;
        if (cmd == "srh_rom_patch") {
            int err = HandleSrhRomPatch(stpwmt_fd, patch_dir);
            resp = (err == 0) ? "ok" : StringPrintf("resp_%d", err);
        } else {
            resp = "cmd not found";
        }

        LOG(INFO) << "cmd(" << cmd << ") resp(" << resp << ")";

        ssize_t written = TEMP_FAILURE_RETRY(write(stpwmt_fd, resp.data(), resp.size()));
        if (written != static_cast<ssize_t>(resp.size())) {
            PLOG(ERROR) << "Failed writing response '" << resp << "' to " << kStpWmtDev << " ("
                        << written << ")";
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (!ParseOptions(argc, argv, &opts)) {
        return EXIT_FAILURE;
    }

    unique_fd signal_read;
    unique_fd signal_write;
    if (!SetupSignals(&signal_read, &signal_write)) {
        return EXIT_FAILURE;
    }

    int chip_id = -1;
    bool need_set_driver_ready = false;

    if (GetProperty(kDriverReadyProp, "") == "yes") {
        LOG(INFO) << "CONNSYS driver is already ready, skipping hardware detection";
    } else if (IsLauncherInvocation(argv[0])) {
        LOG(INFO) << "Invoked as wmt_launcher, waiting for " << kDriverReadyProp;
        if (!WaitForDriverReady(signal_read.get())) return 0;
    } else {
        unique_fd detect_fd = OpenDetectDev(signal_read.get());
        if (!detect_fd.ok()) return 0;
        if (!InitDriver(detect_fd.get(), signal_read.get(), &chip_id)) {
            return (g_stop_signal != 0) ? 0 : EXIT_FAILURE;
        }
        need_set_driver_ready = true;
    }

    // Open /dev/stpwmt and configure the STP HIF mode before publishing
    // vendor.connsys.driver.ready=yes so sub-module drivers triggered by init cannot
    // race ahead of HIF configuration. Fall back to setting driver.ready after 3 s
    // if the device node has not appeared yet.
    unique_fd stpwmt_fd;
    for (int tries = 0; g_stop_signal == 0; ++tries) {
        stpwmt_fd.reset(TEMP_FAILURE_RETRY(open(kStpWmtDev, O_RDWR | O_NOCTTY | O_CLOEXEC)));
        if (stpwmt_fd.ok()) break;

        if (need_set_driver_ready && tries + 1 >= kPreReadyStpOpenTries) {
            PLOG(WARNING) << kStpWmtDev << " not ready after "
                          << (kPreReadyStpOpenTries * kDeviceOpenRetryMs) << "ms; setting "
                          << kDriverReadyProp << " early as fallback";
            if (!SetProperty(kDriverReadyProp, "yes")) {
                LOG(ERROR) << "Can't set " << kDriverReadyProp;
                return EXIT_FAILURE;
            }
            need_set_driver_ready = false;
        } else {
            PLOG(WARNING) << "Can't open " << kStpWmtDev;
        }
        if (!SleepOrStop(signal_read.get(), kDeviceOpenRetryMs)) return 0;
    }
    if (!stpwmt_fd.ok()) return 0;

    if (chip_id <= 0) {
        chip_id = QueryChipIdFromWmt(stpwmt_fd.get(), signal_read.get());
        if (chip_id <= 0) return (g_stop_signal != 0) ? 0 : EXIT_FAILURE;
    }

    if (IsComboChip(chip_id)) {
        LOG(ERROR) << StringPrintf("Unsupported external combo chip 0x%04x", chip_id);
        return EXIT_FAILURE;
    }

    int stp_mode_arg =
        ((opts.baud & 0xffffff) << 8) | ((opts.fm_mode & 0x0f) << 4) | (opts.stp_mode & 0x0f);
    if (ioctl(stpwmt_fd.get(), WMT_IOCTL_SET_STP_MODE, stp_mode_arg) != 0) {
        PLOG(WARNING) << StringPrintf("SET_STP_MODE(0x%x) failed", stp_mode_arg);
    }
    if (ioctl(stpwmt_fd.get(), WMT_IOCTL_SET_LAUNCHER_KILL, 0) != 0) {
        PLOG(WARNING) << "SET_LAUNCHER_KILL(0) failed";
    }

    if (need_set_driver_ready) {
        if (!SetProperty(kDriverReadyProp, "yes")) {
            LOG(ERROR) << "Can't set " << kDriverReadyProp;
            return EXIT_FAILURE;
        }
    }

    if (!SetProperty(kForMetaReadyProp, "yes")) {
        LOG(WARNING) << "Can't set " << kForMetaReadyProp;
    }

    int pwr_arg = (opts.pwr_on >= 1) ? 2 : 1;
    int raw_stpwmt_fd = stpwmt_fd.get();
    int raw_sig_fd = signal_read.get();
    std::thread pwr_thread([raw_stpwmt_fd, raw_sig_fd, pwr_arg]() {
        pthread_setname_np(pthread_self(), "pwr_on_conn");
        PowerOnConnsys(raw_stpwmt_fd, raw_sig_fd, pwr_arg);
        g_pwr_thread_done.store(true, std::memory_order_release);
    });

    int exit_code = RunCommandLoop(stpwmt_fd.get(), signal_read.get(), opts.patch_dir);

    if (g_stop_signal != 0) {
        LOG(INFO) << "Received signal " << g_stop_signal << ", notifying kernel before exit";
        if (ioctl(stpwmt_fd.get(), WMT_IOCTL_SET_LAUNCHER_KILL, 1) != 0) {
            PLOG(WARNING) << "SET_LAUNCHER_KILL(1) failed";
        }
    }

    if (pwr_thread.joinable()) {
        for (int i = 0; i < 10 && !g_pwr_thread_done.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (g_pwr_thread_done.load(std::memory_order_acquire)) {
            pwr_thread.join();
        } else {
            pwr_thread.detach();
        }
    }

    g_signal_write_fd = -1;
    return exit_code;
}
