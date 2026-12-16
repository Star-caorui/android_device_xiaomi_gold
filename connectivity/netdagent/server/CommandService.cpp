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

#define LOG_TAG "NetdagentService"
#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <errno.h>
#include <log/log.h>
#include <stdlib.h>
#include <string.h>

#include "CommandService.h"

using ::aidl::vendor::mediatek::hardware::netdagent::INetdagents;
using android::netdagent::CommandService;

CommandService::CommandService(int maxThreads, std::string serviceName) {
    mMaxThreads = maxThreads;
    mName = serviceName;
    mThread = 0;
    mCommandDispatchList = new tCommandDispatchList();
    registerCmd(new FirewallCmd());
    registerCmd(new ThrottleCmd());
    registerCmd(new NetworkCmd());
}

CommandService::~CommandService() {
    for (auto it = mCommandDispatchList->begin(); it != mCommandDispatchList->end();) {
        delete (*it);
        it = mCommandDispatchList->erase(it);
    }
    delete mCommandDispatchList;
}

int CommandService::startService() {
    if (pthread_create(&mThread, NULL, CommandService::threadStart, this)) {
        ALOGE("pthread_create (%s)", strerror(errno));
        return -1;
    }
    return 0;
}

void* CommandService::threadStart(void* obj) {
    CommandService* me = reinterpret_cast<CommandService*>(obj);
    me->runListener();
    pthread_exit(NULL);
    return NULL;
}

void CommandService::runListener() {
    ABinderProcess_setThreadPoolMaxThreadCount(mMaxThreads);
    const std::string instance = std::string() + INetdagents::descriptor + "/" + mName;
    ALOGD("%s register service", instance.c_str());
    binder_status_t status = AServiceManager_addService(this->asBinder().get(), instance.c_str());
    CHECK(status == STATUS_OK);
    ABinderProcess_joinThreadPool();
    ALOGE("register %s EXIT", mName.c_str());
}

::ndk::ScopedAStatus CommandService::dispatchNetdagentCmd(const std::string& cmd,
                                                          bool* _aidl_return) {
    char* cmdBuffer = strdup(cmd.c_str());
    if (cmdBuffer == nullptr) {
        ALOGE("memory runs out\n");
        *_aidl_return = false;
        return ::ndk::ScopedAStatus::ok();
    }

    const char* delim = " ";
    char* saveptr = nullptr;
    char* token = nullptr;
    char* argv[CMD_ARG_COUNT] = {nullptr};
    int argc = 0;
    int res = 0;

    token = strtok_r(cmdBuffer, delim, &saveptr);
    while (token != nullptr) {
        if (argc >= CMD_ARG_COUNT) {
            ALOGE("Command contains too many parameters\n");
            res = -1;
            goto _release;
        }
        argv[argc] = strdup(token);
        if (argv[argc] == nullptr) {
            ALOGE("memory runs out\n");
            res = -1;
            goto _release;
        }
        argc++;
        token = strtok_r(nullptr, delim, &saveptr);
    }

    if (argc < 1 || strcmp(argv[0], "netdagent")) {
        ALOGE("unknown command %s\n", cmd.c_str());
        res = -1;
        goto _release;
    }
    if (argc < 2) {
        ALOGE("Missing command %s\n", cmd.c_str());
        res = -1;
        goto _release;
    }
#ifdef MTK_DEBUG
    ALOGI("Netdagent command %s\n", cmd.c_str());
#endif
    {
        android::netdagent::AutoMutexLock serviceLock(mServiceLock);
        for (auto it = mCommandDispatchList->begin(); it != mCommandDispatchList->end(); ++it) {
            if (!strcmp(argv[1], (*it)->getCommand())) {
                if ((*it)->runCommand(argc - 1, &argv[1])) {
                    ALOGE("run command %s failed\n", (*it)->getCommand());
                    res = -1;
                } else {
                    res = 1;
                }
            }
        }
    }

    if (!res) {
        ALOGE("unknown command %s\n", cmd.c_str());
        res = -1;
    }

_release:
    for (int i = 0; i < argc; i++) {
        free(argv[i]);
    }
    free(cmdBuffer);
    *_aidl_return = (res == 1);
    return ::ndk::ScopedAStatus::ok();
}
