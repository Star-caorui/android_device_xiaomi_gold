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
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <mtk_log.h>
#include <net_cap.h>

#define WA_LOG_TAG "wpfa_iptable_android"
#define ARRAY_SIZE(x) (sizeof(x) / sizeof(*(x)))

void dumpArgs(char** args) {
    if (args == nullptr) {
        mtkLogE(WA_LOG_TAG, "dumpArgs called with NULL argument");
        return;
    }

    char argsOut[460] = {0};
    size_t pos = 0;
    for (size_t i = 0; i < 20 && args[i] != nullptr; ++i) {
        if (args[i][0] != '\0') {
            size_t len = strlen(args[i]);
            for (size_t j = 0; j < len; ++j) {
                if (pos <= 457) {
                    argsOut[pos++] = args[i][j];
                }
            }
        }
        if (pos <= 458) {
            argsOut[pos++] = ' ';
        }
    }
    argsOut[pos] = '\0';
    mtkLogE(WA_LOG_TAG, "argsOut = %s", argsOut);
}

int wpfaExecIptable(char** args) {
    char returns[1000];
    int pipefd[2];

    sigset_t blockset;
    sigset_t oldset;
    sigemptyset(&blockset);
    sigaddset(&blockset, SIGINT);
    sigaddset(&blockset, SIGQUIT);
    pthread_sigmask(SIG_BLOCK, &blockset, &oldset);

    if (pipe(pipefd) != 0) {
        mtkLogE(WA_LOG_TAG, "***ERROR: pipe failed, but no need to return to keep original flow.");
    }

    pid_t pid;
    int status = 0;
    memset(returns, '\0', sizeof(returns));

    mtkLogD(WA_LOG_TAG, "forking");
    if ((pid = fork()) < 0) {
        mtkLogE(WA_LOG_TAG, "***ERROR: forking child process failed");
        exit(1);
    } else if (pid == 0) {
        pthread_sigmask(SIG_SETMASK, &oldset, nullptr);
        close(pipefd[0]);
        dup2(pipefd[1], 1);
        dup2(pipefd[1], 2);

        if (execvp(args[0], args) < 0) {
            mtkLogE(WA_LOG_TAG, "***ERROR: exec failed: %s\n", strerror(errno));
            dumpArgs(args);
            close(pipefd[1]);
            _exit(1);
        }
        return WPFA_IPTABLE_POLL_WAIT_ERR;
    } else {
        close(pipefd[1]);
        returns[0] = '\0';
        int parent_read = pipefd[0];
        int b = 0;
        int found_child = 0;
        struct pollfd poll_fds[] = {
                {
                        .fd = parent_read,
                        .events = POLLIN,
                        .revents = 0,
                },
        };
        mtkLogD(WA_LOG_TAG, "wait polling");

        while (!found_child) {
            int poll_ret = TEMP_FAILURE_RETRY(poll(poll_fds, ARRAY_SIZE(poll_fds), 10000));
            if (poll_ret < 0) {
                mtkLogE(WA_LOG_TAG, "poll failed");
                if (errno != EINTR) {
                    mtkLogE(WA_LOG_TAG, "poll failed, returned an error: %s", strerror(errno));
                }
                goto err_poll;
            }
            if (poll_ret == 0) {
                mtkLogE(WA_LOG_TAG, "poll failed, timeout occured");
            }
            if (poll_fds[0].revents & POLLERR) {
                mtkLogE(WA_LOG_TAG, "poll() recv POLLERR, return");
                goto err_poll;
            }
            if (poll_fds[0].revents & POLLIN) {
                ssize_t sz = TEMP_FAILURE_RETRY(
                        read(parent_read, &returns[b], sizeof(returns) - 1 - b));
                if (sz > 0) {
                    b += static_cast<int>(sz);
                }
            }
            if (poll_fds[0].revents & POLLHUP) {
                mtkLogD(WA_LOG_TAG, "poll() recv POLLHUP, pid=%d", pid);
                int ret = TEMP_FAILURE_RETRY(waitpid(pid, &status, 0));
                if (ret < 0) {
                    mtkLogE(WA_LOG_TAG, "waitpid failed with %s\n", strerror(errno));
                    goto err_waitpid;
                }
                if (ret > 0) {
                    found_child = 1;
                }
            }
        }

        mtkLogI(WA_LOG_TAG, "poll()done, b = %d,  and executeIptable returns=%s", b, returns);
        close(pipefd[0]);
        if (b != 0) {
            mtkLogE(WA_LOG_TAG, "error in executeIptable, return");
            if ((b & ~1) == 46) {
                return WPFA_IPTABLE_NO_CHAIN;
            }
            if ((b & ~1) == 32) {
                return WPFA_IPTABLE_CHAIN_EXISTS;
            }
            return WPFA_IPTABLE_EXEC_FALED;
        }
        return WPFA_IPTABLE_EXEC_OVER;

    err_poll:
    err_waitpid:
        close(pipefd[0]);
        return WPFA_IPTABLE_POLL_WAIT_ERR;
    }
}
