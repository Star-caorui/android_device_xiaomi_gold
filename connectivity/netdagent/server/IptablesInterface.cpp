/*
 * Copyright (C) 2021 The Android Open Source Project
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

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#define LOG_TAG "NetdagentIptables"
#include <forkexecwrap/fork_exec_wrap.h>
#include "IptablesInterface.h"
#include "log/log.h"

namespace android {
namespace netdagent {

static void logExecError(const char* argv[], int res, int status) {
    const char** argp = argv;
    std::string args = "";
    while (*argp) {
        args += *argp;
        args += ' ';
        argp++;
    }
    ALOGE("exec() res=%d, status=%d for %s", res, status, args.c_str());
}

static int execCommand(int argc, const char* argv[], bool silent) {
    int res;
    int status;

    res = android_fork_execvp(argc, (char**)argv, &status, false, !silent);
    if (res || !WIFEXITED(status) || WEXITSTATUS(status)) {
        if (!silent) {
            logExecError(argv, res, status);
        }
        if (res) return res;
        if (!WIFEXITED(status)) return ECHILD;
    }
    return WEXITSTATUS(status);
}

static int execIptables(IptablesTarget target, bool silent, va_list args) {
    std::vector<const char*> argv;
    argv.push_back(NULL);
    const char* arg;

    // Wait to avoid failure due to another process holding the lock
    argv.push_back("-w");

    do {
        arg = va_arg(args, const char*);
        argv.push_back(arg);
    } while (arg);

#ifdef MTK_DEBUG
    const char** temp = argv.data() + 1;
    std::string debug = "";
    while (*temp) {
        debug += *temp;
        debug += " ";
        temp++;
    }
    ALOGI("execIptables %s\n", debug.c_str());
#endif

    // argv includes the trailing NULL sentinel; android_fork_execvp expects argc without NULL
    int argc = static_cast<int>(argv.size()) - 1;
    int res = 0;
    if (target == V4 || target == V4V6) {
        argv[0] = IPTABLES_PATH;
        res |= execCommand(argc, argv.data(), silent);
    }
    if (target == V6 || target == V4V6) {
        argv[0] = IP6TABLES_PATH;
        res |= execCommand(argc, argv.data(), silent);
    }
    return res;
}

int execIptables(IptablesTarget target, ...) {
    va_list args;
    va_start(args, target);
    int res = execIptables(target, false, args);
    va_end(args);
    return res;
}

int execIptablesSilently(IptablesTarget target, ...) {
    va_list args;
    va_start(args, target);
    int res = execIptables(target, true, args);
    va_end(args);
    return res;
}

static int execNdcCmd(const char* command, bool silent, va_list args) {
    std::vector<const char*> argv;
    argv.push_back(NULL);
    const char* arg;
    argv.push_back(command);
    do {
        arg = va_arg(args, const char*);
        argv.push_back(arg);
    } while (arg);

#ifdef MTK_DEBUG
    const char** temp = argv.data() + 1;
    std::string debug = "";
    while (*temp) {
        debug += *temp;
        debug += " ";
        temp++;
    }
    ALOGI("execNdcCmd %s\n", debug.c_str());
#endif

    argv[0] = NDC_PATH;
    return execCommand(static_cast<int>(argv.size()) - 1, argv.data(), silent);
}

int execNdcCmd(const char* command, ...) {
    va_list args;
    va_start(args, command);
    int res = execNdcCmd(command, false, args);
    va_end(args);
    return res;
}

static int execIpCmd(int family, bool silent, va_list args) {
    std::vector<const char*> argv;
    argv.push_back(NULL);
    argv.push_back(NULL);
    const char* arg;

    do {
        arg = va_arg(args, const char*);
        argv.push_back(arg);
    } while (arg);

#ifdef MTK_DEBUG
    const char** temp = argv.data() + 2;
    std::string debug = "";
    while (*temp) {
        debug += *temp;
        debug += " ";
        temp++;
    }
    ALOGI("execIpCmd %s\n", debug.c_str());
#endif

    int argc = static_cast<int>(argv.size()) - 1;
    int res = 0;
    argv[0] = IP_PATH;
    if (family == AF_INET) {
        argv[1] = "-4";
        res |= execCommand(argc, argv.data(), silent);
    }
    if (family == AF_INET6) {
        argv[1] = "-6";
        res |= execCommand(argc, argv.data(), silent);
    }
    return res;
}

int execIpCmd(int family, ...) {
    va_list args;
    va_start(args, family);
    int res = execIpCmd(family, false, args);
    va_end(args);
    return res;
}

int system_nosh(const char* command) {
    char buffer[255];
    char* argp[32];
    char* next = buffer;
    char* tmp;
    int i = 0;

    if (!command) return 1;

    if (strnlen(command, sizeof(buffer) - 1) == sizeof(buffer) - 1) {
        errno = E2BIG;
        return -1;
    }
    snprintf(buffer, sizeof(buffer), "%s", command);
    while ((tmp = strsep(&next, " "))) {
        argp[i++] = tmp;
        if (i == 32) {
            errno = E2BIG;
            return -1;
        }
    }
    argp[i] = NULL;
    return android_fork_execvp(i, (char**)argp, NULL, false, false);
}

int execTcCmd(const char* cmd) {
    char* buffer = nullptr;
    size_t len = strnlen(cmd, 255);

    if (len == 255) {
        ALOGE("tc command too long");
        errno = E2BIG;
        return -1;
    }

    if (asprintf(&buffer, "%s %s", TC_PATH, cmd) == -1) {
        errno = ENOMEM;
        return -1;
    }
#ifdef MTK_DEBUG
    ALOGI("execTcCmd, %s\n", buffer);
#endif
    int res = system_nosh(buffer);
    free(buffer);
    return res;
}

void createChildChains(IptablesTarget target, const char* table, const char* op,
                       const char* parentChain, const char** childChains) {
    const char** childChain = childChains;
    do {
        execIptablesSilently(target, "-t", table, "-D", parentChain, "-j", *childChain, NULL);
        execIptablesSilently(target, "-t", table, "-F", *childChain, NULL);
        execIptablesSilently(target, "-t", table, "-X", *childChain, NULL);
        execIptables(target, "-t", table, "-N", *childChain, NULL);
        execIptables(target, "-t", table, op, parentChain, "-j", *childChain, NULL);
    } while (*(++childChain) != NULL);
}

}  // namespace netdagent
}  // namespace android
