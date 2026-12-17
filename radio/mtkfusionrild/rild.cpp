/*
 * Copyright (C) 2021 The Android Open Source Project
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "RILD"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include <vector>

#include <mtk_log.h>
#include <mtk_properties.h>
#include <mtkconfigutils.h>

namespace {

constexpr char kLibPathProperty[] = "vendor.rild.libpath";
constexpr char kLibArgsProperty[] = "vendor.rild.libargs";
constexpr int kMaxRilds = 3;
constexpr size_t kMaxClientIdLength = 2;
constexpr size_t kMaxServiceNameLength = 20;
constexpr int kRilSapSocket = 1;

using RIL_Token = void*;
using RIL_TimedCallback = void (*)(void*);

struct RIL_RadioFunctions;

using RIL_OnRequestCompleteFn = void (*)(RIL_Token t, int e, void* response, size_t responselen);
using RIL_OnUnsolicitedResponseFn = void (*)(int unsolResponse, const void* data, size_t datalen,
                                             int socket_id);
using RIL_RequestTimedCallbackFn = void (*)(RIL_TimedCallback callback, void* param,
                                            const struct timeval* relativeTime);
using RIL_OnRequestAckFn = void (*)(RIL_Token t);

// Matches MediaTek's 7-pointer RIL_Env layout (56 bytes on arm64) in telephony/mtk_ril.h
// and stock mtkfusionrild (.data 0x5018..0x5050).
struct RIL_Env {
    RIL_OnRequestCompleteFn OnRequestComplete;
    RIL_OnUnsolicitedResponseFn OnUnsolicitedResponse;
    RIL_RequestTimedCallbackFn RequestTimedCallback;
    RIL_OnRequestAckFn OnRequestAck;
    void* reserved[3];
};

static_assert(sizeof(RIL_Env) == 56);
static_assert(offsetof(RIL_Env, OnRequestComplete) == 0);
static_assert(offsetof(RIL_Env, OnUnsolicitedResponse) == 8);
static_assert(offsetof(RIL_Env, RequestTimedCallback) == 16);
static_assert(offsetof(RIL_Env, OnRequestAck) == 24);

using RIL_InitFn = const RIL_RadioFunctions* (*)(const RIL_Env* env, int argc, char** argv);
using RIL_StartEventLoopFn = void (*)();
using RIL_InitLockMutexFn = void (*)();
using RIL_RegisterFn = void (*)(const RIL_RadioFunctions* callbacks);
using RIL_RegisterSocketFn = void (*)(RIL_InitFn rilUimInit, int socketType, int argc, char** argv);
using RilcThreadPoolFn = void (*)();

volatile sig_atomic_t g_is_reseted = 0;

bool IsMipcSupport() {
    char prop_value[MTK_PROPERTY_VALUE_MAX] = {0};
    mtk_property_get("ro.vendor.mtk_mipc_support", prop_value, "0");
    return strcmp(prop_value, "1") == 0;
}

bool IsUserLoad() {
    char prop_emulation[MTK_PROPERTY_VALUE_MAX] = {0};
    mtk_property_get("vendor.ril.emulation.userload", prop_emulation, "0");
    if (strcmp(prop_emulation, "1") == 0) {
        return true;
    }
    char prop_type[MTK_PROPERTY_VALUE_MAX] = {0};
    mtk_property_get("ro.build.type", prop_type, "");
    return strcmp(prop_type, "user") == 0;
}

void SignalTreatment(int sig) {
    mtkLogD(LOG_TAG, "signal_no=%d", sig);
    switch (sig) {
        case SIGUSR1:
            mtkLogD(LOG_TAG, "SIGUSR1");
            break;
        case SIGUSR2:
            mtkLogD(LOG_TAG, "SIGUSR2");
            break;
        case SIGSEGV:
        case SIGABRT:
        case SIGPIPE:
        case SIGILL:
        case SIGBUS:
        case SIGFPE:
            if (g_is_reseted) {
                mtkLogE(LOG_TAG, "already reset");
                return;
            }
            mtkLogE(LOG_TAG, "trigger TRM");
            mtk_property_set("vendor.ril.mux.report.case", "2");
            mtk_property_set("vendor.ril.muxreport", "1");
            g_is_reseted = 1;
            if (IsMipcSupport()) {
                mtk_property_set("vendor.ril.mtk.restart", "1");
            }
            break;
        default:
            exit(2);
    }
}

void MtkInitSignals() {
    if (signal(SIGUSR1, SignalTreatment) == SIG_ERR) {
        mtkLogE(LOG_TAG, "signal SIGUSR1 failed");
    }
    if (signal(SIGUSR2, SignalTreatment) == SIG_ERR) {
        mtkLogE(LOG_TAG, "signal SIGUSR2 failed");
    }

    if (IsUserLoad()) {
        mtkLogD(LOG_TAG, "Setup SIGSEGV signal handling");
        if (signal(SIGSEGV, SignalTreatment) == SIG_ERR) {
            mtkLogE(LOG_TAG, "signal SIGSEGV failed");
        }
        if (signal(SIGABRT, SignalTreatment) == SIG_ERR) {
            mtkLogE(LOG_TAG, "signal SIGABRT failed");
        }
        if (signal(SIGILL, SignalTreatment) == SIG_ERR) {
            mtkLogE(LOG_TAG, "signal SIGILL failed");
        }
        if (signal(SIGPIPE, SignalTreatment) == SIG_ERR) {
            mtkLogE(LOG_TAG, "signal SIGPIPE failed");
        }
        if (signal(SIGBUS, SignalTreatment) == SIG_ERR) {
            mtkLogE(LOG_TAG, "signal SIGBUS failed");
        }
        if (signal(SIGFPE, SignalTreatment) == SIG_ERR) {
            mtkLogE(LOG_TAG, "signal SIGFPE failed");
        }
    }
}

void SetDynamicMsimConfig() {
    FeatureValue feature_old = {};
    FeatureValue feature_new = {};
    mtkGetFeature(CONFIG_SIM_MODE, &feature_old);
    mtk_property_set("persist.vendor.radio.msimmode", feature_old.value);

    if (strcmp(feature_old.value, "dsda") == 0) {
        return;
    }

    char prop_value[MTK_PROPERTY_VALUE_MAX] = {0};
    mtk_property_get("ro.boot.opt_sim_count", prop_value, "0");
    if (prop_value[0] == '0') {
        mtk_property_get("persist.vendor.radio.multisimslot", prop_value, "0");
    }

    const char* mode = nullptr;
    switch (prop_value[0]) {
        case '1':
            mode = "ss";
            break;
        case '2':
            mode = "dsds";
            break;
        case '3':
            mode = "tsts";
            break;
        case '4':
            mode = "qsqs";
            break;
        default:
            return;
    }

    strncpy(feature_new.value, mode, 10);
    mtkSetFeature(CONFIG_SIM_MODE, &feature_new);
    mtk_property_set("persist.vendor.radio.msimmode", mode);
}

[[noreturn]] void Usage(const char* argv0) {
    fprintf(stderr, "Usage: %s -l <ril impl library> [-- <args for impl library>]\n", argv0);
    exit(EXIT_FAILURE);
}

template <typename T>
T LoadSymbol(void* handle, const char* name) {
    dlerror();
    auto sym = reinterpret_cast<T>(dlsym(handle, name));
    const char* err = dlerror();
    if (err != nullptr || sym == nullptr) {
        mtkLogE(LOG_TAG, "Cannot resolve %s: %s", name, err != nullptr ? err : "null symbol");
        return nullptr;
    }
    return sym;
}

}  // namespace

int main(int argc, char** argv) {
    mtkLogD(LOG_TAG, "**RIL Proxy Started**");
    mtkLogD(LOG_TAG, "**RILd param count=%d**", argc);

    const bool mipc_support = IsMipcSupport();
    if (!mipc_support) {
        char mux_start[MTK_PROPERTY_VALUE_MAX] = {0};
        mtk_property_get("vendor.ril.mux.start", mux_start, "0");
        if (mux_start[0] == '0') {
            mtkLogE(LOG_TAG, "RILD is not started by muxd, TRM");
            mtk_property_set("vendor.ril.disable.eboot", "1");
            mtk_property_set("vendor.ril.mux.report.case", "2");
            mtk_property_set("vendor.ril.muxreport", "1");
            return 0;
        }
        mtk_property_set("vendor.ril.mux.start", "0");
    }

    SetDynamicMsimConfig();
    MtkInitSignals();
    umask(S_IRGRP | S_IWGRP | S_IXGRP | S_IROTH | S_IWOTH | S_IXOTH);

    const char* ril_lib_path = nullptr;
    char default_client_id[] = "0";
    char* client_id = default_client_id;
    bool has_lib_args = false;
    int arg_index = 1;

    while (arg_index < argc) {
        if (strcmp(argv[arg_index], "-l") == 0 && (argc - arg_index > 1)) {
            if (mipc_support) {
                mtkLogD(LOG_TAG, "**fusion mipc ril Started**");
                ril_lib_path = "libmtkmipc-ril.so";
            } else {
                ril_lib_path = argv[arg_index + 1];
            }
            arg_index += 2;
        } else if (strcmp(argv[arg_index], "--") == 0) {
            ++arg_index;
            has_lib_args = true;
            break;
        } else if (strcmp(argv[arg_index], "-c") == 0 && (argc - arg_index > 1)) {
            client_id = argv[arg_index + 1];
            arg_index += 2;
        } else {
            Usage(argv[0]);
        }
    }

    if (atoi(client_id) >= kMaxRilds) {
        mtkLogE(LOG_TAG, "Max Number of rild's supported is: %d", kMaxRilds);
        return 0;
    }

    void* fusion = dlopen("librilfusion.so", RTLD_NOW | RTLD_GLOBAL);
    if (fusion == nullptr) {
        mtkLogE(LOG_TAG, "dlopen librilfusion.so failed: %s", dlerror());
        return EXIT_FAILURE;
    }

    auto* service_name_base = LoadSymbol<char*>(fusion, "ril_service_name_base");
    auto* service_name = LoadSymbol<char*>(fusion, "ril_service_name");
    auto start_event_loop = LoadSymbol<RIL_StartEventLoopFn>(fusion, "RIL_startEventLoop");
    auto init_lock_mutex =
            LoadSymbol<RIL_InitLockMutexFn>(fusion, "RIL_initReadAndWriteLockOwnerListMutex");
    auto ril_register = LoadSymbol<RIL_RegisterFn>(fusion, "RIL_register");
    auto ril_register_socket = LoadSymbol<RIL_RegisterSocketFn>(fusion, "RIL_register_socket");
    auto thread_pool = LoadSymbol<RilcThreadPoolFn>(fusion, "rilc_thread_pool");

    static RIL_Env s_ril_env = {};
    s_ril_env.OnRequestComplete =
            LoadSymbol<RIL_OnRequestCompleteFn>(fusion, "RIL_onRequestComplete");
    s_ril_env.OnUnsolicitedResponse =
            LoadSymbol<RIL_OnUnsolicitedResponseFn>(fusion, "RIL_onUnsolicitedResponse");
    s_ril_env.RequestTimedCallback =
            LoadSymbol<RIL_RequestTimedCallbackFn>(fusion, "RIL_requestTimedCallback");
    s_ril_env.OnRequestAck = LoadSymbol<RIL_OnRequestAckFn>(fusion, "RIL_onRequestAck");

    if (service_name_base == nullptr || service_name == nullptr || start_event_loop == nullptr ||
        init_lock_mutex == nullptr || ril_register == nullptr || ril_register_socket == nullptr ||
        thread_pool == nullptr || s_ril_env.OnRequestComplete == nullptr ||
        s_ril_env.OnUnsolicitedResponse == nullptr || s_ril_env.RequestTimedCallback == nullptr ||
        s_ril_env.OnRequestAck == nullptr) {
        return EXIT_FAILURE;
    }

    if (strncmp(client_id, "0", kMaxClientIdLength) != 0) {
        snprintf(service_name, kMaxServiceNameLength, "%s%s", service_name_base, client_id);
    }

    char prop_lib_path[MTK_PROPERTY_VALUE_MAX] = {0};
    if (ril_lib_path == nullptr) {
        if (mtk_property_get(kLibPathProperty, prop_lib_path, nullptr) == 0) {
            thread_pool();
            mtkLogD(LOG_TAG, "RIL_Init starting sleep loop");
            while (true) {
                sleep(UINT32_MAX);
            }
        }
        ril_lib_path = prop_lib_path;
    }

    mtkLogD(LOG_TAG, "rilLibPath:%s", ril_lib_path);
    void* dl_handle = dlopen(ril_lib_path, RTLD_NOW);
    if (dl_handle == nullptr) {
        mtkLogE(LOG_TAG, "dlopen failed: %s", dlerror());
        return EXIT_FAILURE;
    }

    start_event_loop();

    auto ril_init = reinterpret_cast<RIL_InitFn>(dlsym(dl_handle, "RIL_Init"));
    if (ril_init == nullptr) {
        mtkLogE(LOG_TAG, "RIL_Init not defined or exported in %s\n", ril_lib_path);
        return EXIT_FAILURE;
    }

    dlerror();
    auto ril_uim_init = reinterpret_cast<RIL_InitFn>(dlsym(dl_handle, "RIL_SAP_Init"));
    const char* err_str = dlerror();
    if (err_str != nullptr) {
        mtkLogW(LOG_TAG, "RIL_SAP_Init not defined or exported in %s: %s\n", ril_lib_path, err_str);
        ril_uim_init = nullptr;
    } else if (ril_uim_init == nullptr) {
        mtkLogW(LOG_TAG, "RIL_SAP_Init defined as null in %s. SAP Not usable\n", ril_lib_path);
    }

    std::vector<char*> ril_argv{argv[0]};
    char prop_args[MTK_PROPERTY_VALUE_MAX] = {0};
    if (has_lib_args) {
        for (int i = arg_index; i < argc; ++i) {
            ril_argv.push_back(argv[i]);
        }
    } else {
        mtk_property_get(kLibArgsProperty, prop_args, "");
        char* saveptr = nullptr;
        for (char* tok = strtok_r(prop_args, " ", &saveptr); tok != nullptr;
             tok = strtok_r(nullptr, " ", &saveptr)) {
            ril_argv.push_back(tok);
        }
    }

    init_lock_mutex();

    char opt_c[] = "-c";
    ril_argv.push_back(opt_c);
    ril_argv.push_back(client_id);
    const int ril_argc = static_cast<int>(ril_argv.size());
    ril_argv.push_back(nullptr);
    mtkLogD(LOG_TAG, "RIL_Init argc = %d clientId = %s", ril_argc, client_id);

    const RIL_RadioFunctions* funcs = ril_init(&s_ril_env, ril_argc, ril_argv.data());
    mtkLogD(LOG_TAG, "RIL_Init rilInit completed");

    ril_register(funcs);
    mtkLogD(LOG_TAG, "RIL_Init RIL_register completed");

    if (ril_uim_init != nullptr) {
        mtkLogD(LOG_TAG, "RIL_register_socket started");
        ril_register_socket(ril_uim_init, kRilSapSocket, ril_argc, ril_argv.data());
    }
    mtkLogD(LOG_TAG, "RIL_register_socket completed");

    thread_pool();
    mtkLogD(LOG_TAG, "RIL_Init starting sleep loop");
    while (true) {
        sleep(UINT32_MAX);
    }
}
