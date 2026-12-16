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

#include <errno.h>
#include <memory>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define LOG_TAG "Netdagent"
#include "log/log.h"

#include "CommandController.h"
#include "CommandService.h"

using android::netdagent::CommandController;
using android::netdagent::CommandService;
using android::netdagent::gCtls;

std::shared_ptr<CommandService> gCs = nullptr;

static void blockSigpipe() {
    sigset_t mask;

    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) != 0) ALOGW("WARNING: SIGPIPE not blocked\n");
}

int main() {
    const int BINDER_MAXTHREAD = 10;

    gCtls = new CommandController();
    blockSigpipe();

    gCs = ::ndk::SharedRefBase::make<CommandService>(BINDER_MAXTHREAD);
    ALOGI(" Create CommandService  successfully");
    if (gCs->startService()) {
        ALOGE("Unable to start CommandService");
        exit(1);
    }

    while (1) sleep(30);
    ALOGI("Netdagent exiting");
    exit(0);
}
