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

#include "fork_exec_wrap.h"

#include <cutils/klog.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <log/log.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#define ARRAY_SIZE(x) (sizeof(x) / sizeof(*(x)))
#define MIN_VAL(a, b) (((a) < (b)) ? (a) : (b))

static pthread_mutex_t fd_mutex = PTHREAD_MUTEX_INITIALIZER;

#define ERROR(fmt, ...)                                     \
    do {                                                    \
        fprintf(stderr, fmt, ##__VA_ARGS__);                \
        ALOG(LOG_ERROR, "logwrapper", fmt, ##__VA_ARGS__);  \
    } while (0)

#define FATAL_CHILD(fmt, ...)         \
    do {                              \
        ERROR(fmt, ##__VA_ARGS__);    \
        _exit(-1);                    \
    } while (0)

#define MAX_KLOG_TAG 16
#define BEGINNING_BUF_SIZE 0x1000
#define ENDING_BUF_SIZE 0x1000

struct beginning_buf {
    char* buf;
    size_t alloc_len;
    size_t buf_size;
    size_t used_len;
};

struct ending_buf {
    char* buf;
    ssize_t alloc_len;
    ssize_t buf_size;
    ssize_t used_len;
    int read;
    int write;
};

struct abbr_buf {
    struct beginning_buf b_buf;
    struct ending_buf e_buf;
    int beginning_buf_full;
};

struct log_info {
    int log_target;
    char klog_fmt[MAX_KLOG_TAG * 2];
    const char* btag;
    bool abbreviated;
    FILE* fp;
    struct abbr_buf a_buf;
};

static int add_line_to_linear_buf(struct beginning_buf* b_buf, const char* line, size_t line_len) {
    if ((line_len + b_buf->used_len) > b_buf->buf_size) {
        return 1;
    }
    memcpy(b_buf->buf + b_buf->used_len, line, line_len);
    b_buf->used_len += line_len;
    return 0;
}

static void add_line_to_circular_buf(struct ending_buf* e_buf, const char* line,
                                     ssize_t line_len) {
    if (e_buf->buf == nullptr || line_len > e_buf->buf_size) {
        return;
    }

    ssize_t free_len = e_buf->buf_size - e_buf->used_len;
    if (line_len > free_len) {
        ssize_t needed_space = line_len - free_len;
        e_buf->read = (e_buf->read + needed_space) % e_buf->buf_size;
        e_buf->used_len -= needed_space;
    }

    ssize_t cnt = MIN_VAL(line_len, e_buf->buf_size - e_buf->write);
    memcpy(e_buf->buf + e_buf->write, line, cnt);
    if (cnt < line_len) {
        memcpy(e_buf->buf, line + cnt, line_len - cnt);
    }
    e_buf->used_len += line_len;
    e_buf->write = (e_buf->write + line_len) % e_buf->buf_size;
}

static void do_log_line(struct log_info* info, const char* line) {
    if (info->log_target & LOG_KLOG) {
        klog_write(6, info->klog_fmt, line);
    }
    if (info->log_target & LOG_ALOG) {
        ALOG(LOG_INFO, info->btag, "%s", line);
    }
    if ((info->log_target & LOG_FILE) && info->fp != nullptr) {
        fprintf(info->fp, "%s\n", line);
    }
}

static void add_line_to_abbr_buf(struct abbr_buf* a_buf, const char* linebuf, int linelen) {
    if (!a_buf->beginning_buf_full) {
        a_buf->beginning_buf_full =
                add_line_to_linear_buf(&a_buf->b_buf, linebuf, static_cast<size_t>(linelen));
    }
    if (a_buf->beginning_buf_full) {
        add_line_to_circular_buf(&a_buf->e_buf, linebuf, linelen);
    }
}

static void log_line(struct log_info* info, const char* line, int len) {
    if (info->abbreviated) {
        add_line_to_abbr_buf(&info->a_buf, line, len);
    } else {
        do_log_line(info, line);
    }
}

static void print_buf_lines(struct log_info* info, char* buf, size_t buf_size) {
    char* line_start = buf;
    for (size_t i = 0; i < buf_size; i++) {
        if (buf[i] == '\n') {
            char c = buf[i + 1];
            buf[i + 1] = '\0';
            do_log_line(info, line_start);
            buf[i + 1] = c;
            line_start = buf + i + 1;
        } else if (buf[i] == '\0') {
            do_log_line(info, line_start);
            break;
        }
    }
}

static void init_abbr_buf(struct abbr_buf* a_buf) {
    memset(a_buf, 0, sizeof(*a_buf));
    char* new_buf = static_cast<char*>(malloc(BEGINNING_BUF_SIZE));
    if (new_buf) {
        a_buf->b_buf.buf = new_buf;
        a_buf->b_buf.alloc_len = BEGINNING_BUF_SIZE;
        a_buf->b_buf.buf_size = BEGINNING_BUF_SIZE - 1;
    }
    new_buf = static_cast<char*>(malloc(ENDING_BUF_SIZE));
    if (new_buf) {
        a_buf->e_buf.buf = new_buf;
        a_buf->e_buf.alloc_len = ENDING_BUF_SIZE;
        a_buf->e_buf.buf_size = ENDING_BUF_SIZE - 1;
    }
}

static void free_abbr_buf(struct abbr_buf* a_buf) {
    free(a_buf->b_buf.buf);
    free(a_buf->e_buf.buf);
}

static void print_abbr_buf(struct log_info* info) {
    struct abbr_buf* a_buf = &info->a_buf;
    if (a_buf->b_buf.alloc_len) {
        print_buf_lines(info, a_buf->b_buf.buf, a_buf->b_buf.used_len);
    }
    if (a_buf->e_buf.used_len == a_buf->e_buf.buf_size) {
        do_log_line(info, "...\n");
    }
    if (a_buf->e_buf.used_len == 0) {
        return;
    }
    if (a_buf->e_buf.read < a_buf->e_buf.write) {
        print_buf_lines(info, a_buf->e_buf.buf + a_buf->e_buf.read,
                        static_cast<size_t>(a_buf->e_buf.used_len));
    } else {
        char* nbuf = static_cast<char*>(malloc(static_cast<size_t>(a_buf->e_buf.alloc_len)));
        if (!nbuf) {
            return;
        }
        ssize_t first_chunk_len = a_buf->e_buf.buf_size - a_buf->e_buf.read;
        memcpy(nbuf, a_buf->e_buf.buf + a_buf->e_buf.read, static_cast<size_t>(first_chunk_len));
        memcpy(nbuf + first_chunk_len, a_buf->e_buf.buf, static_cast<size_t>(a_buf->e_buf.write));
        print_buf_lines(info, nbuf, static_cast<size_t>(first_chunk_len + a_buf->e_buf.write));
        free(nbuf);
    }
}

static int parent(const char* tag, int parent_read, pid_t pid, int* chld_sts, int log_target,
                  bool abbreviated, char* file_path) {
    int status = 0;
    char buffer[4096];
    struct pollfd poll_fds[1];
    poll_fds[0].fd = parent_read;
    poll_fds[0].events = POLLIN;
    poll_fds[0].revents = 0;

    int rc = 0;
    int a = 0;
    int b = 0;
    bool found_child = false;
    char tmpbuf[256];
    struct log_info info;
    memset(&info, 0, sizeof(info));

    const char* slash = tag ? strrchr(tag, '/') : nullptr;
    info.btag = (slash && slash[1] != '\0') ? (slash + 1) : (tag ? tag : "logwrapper");

    if (abbreviated && (log_target == LOG_NONE)) {
        abbreviated = false;
    }
    if (abbreviated) {
        init_abbr_buf(&info.a_buf);
    }
    if (log_target & LOG_KLOG) {
        snprintf(info.klog_fmt, sizeof(info.klog_fmt), "<6>%.*s: %%s\n", MAX_KLOG_TAG, info.btag);
    }
    if ((log_target & LOG_FILE) && !file_path) {
        log_target &= ~LOG_FILE;
    }
    if (log_target & LOG_FILE) {
        int fd = open(file_path, O_WRONLY | O_CREAT | O_CLOEXEC, 0664);
        if (fd < 0) {
            ERROR("Cannot log to file %s\n", file_path);
            log_target &= ~LOG_FILE;
        } else {
            lseek(fd, 0, SEEK_END);
            info.fp = fdopen(fd, "a");
        }
    }

    info.log_target = log_target;
    info.abbreviated = abbreviated;

    while (!found_child) {
        if (TEMP_FAILURE_RETRY(poll(poll_fds, ARRAY_SIZE(poll_fds), -1)) < 0) {
            ERROR("poll failed\n");
            rc = -1;
            goto err_poll;
        }

        if (poll_fds[0].revents & POLLIN) {
            ssize_t sz = TEMP_FAILURE_RETRY(
                    read(parent_read, &buffer[b], sizeof(buffer) - 1 - static_cast<size_t>(b)));
            if (sz > 0) {
                sz += b;
                for (b = 0; b < sz; b++) {
                    if (buffer[b] == '\r') {
                        buffer[b] = abbreviated ? '\n' : '\0';
                    } else if (buffer[b] == '\n') {
                        buffer[b] = '\0';
                        log_line(&info, &buffer[a], b - a);
                        a = b + 1;
                    }
                }

                if (a == 0 && b == static_cast<int>(sizeof(buffer)) - 1) {
                    buffer[b] = '\0';
                    log_line(&info, &buffer[a], b - a);
                    b = 0;
                } else if (a != b) {
                    b -= a;
                    memmove(buffer, &buffer[a], static_cast<size_t>(b));
                    a = 0;
                } else {
                    a = 0;
                    b = 0;
                }
            }
        }

        if (poll_fds[0].revents & POLLHUP) {
            int ret = TEMP_FAILURE_RETRY(waitpid(pid, &status, 0));
            if (ret < 0) {
                rc = errno;
                ALOG(LOG_ERROR, "logwrap", "waitpid failed with %s\n", strerror(errno));
                goto err_waitpid;
            }
            if (ret > 0) {
                found_child = true;
            }
        }
    }

    if (chld_sts != nullptr) {
        *chld_sts = status;
    } else {
        if (WIFEXITED(status)) {
            rc = WEXITSTATUS(status);
        } else {
            rc = -ECHILD;
        }
    }

    if (a != b) {
        buffer[b] = '\0';
        log_line(&info, &buffer[a], b - a);
    }

    if (abbreviated) {
        print_abbr_buf(&info);
    }

    if (WIFEXITED(status)) {
        if (WEXITSTATUS(status)) {
            snprintf(tmpbuf, sizeof(tmpbuf), "%s terminated by exit(%d)\n", info.btag,
                     WEXITSTATUS(status));
            do_log_line(&info, tmpbuf);
        }
    } else if (WIFSIGNALED(status)) {
        snprintf(tmpbuf, sizeof(tmpbuf), "%s terminated by signal %d\n", info.btag,
                 WTERMSIG(status));
        do_log_line(&info, tmpbuf);
    } else if (WIFSTOPPED(status)) {
        snprintf(tmpbuf, sizeof(tmpbuf), "%s stopped by signal %d\n", info.btag, WSTOPSIG(status));
        do_log_line(&info, tmpbuf);
    }

err_waitpid:
err_poll:
    if ((log_target & LOG_FILE) && info.fp != nullptr) {
        fclose(info.fp);
    }
    if (abbreviated) {
        free_abbr_buf(&info.a_buf);
    }
    return rc;
}

static void child(int argc, char* argv[]) {
    std::vector<char*> argv_child(static_cast<size_t>(argc) + 1, nullptr);
    for (int i = 0; i < argc; i++) {
        argv_child[static_cast<size_t>(i)] = argv[i];
    }
    argv_child[static_cast<size_t>(argc)] = nullptr;

    if (execvp(argv_child[0], argv_child.data())) {
        FATAL_CHILD("executing %s failed: %s\n", argv_child[0], strerror(errno));
    }
}

int android_fork_execvp_ext(int argc, char* argv[], int* status, bool ignore_int_quit,
                            int log_target, bool abbreviated, char* file_path, void* unused_opts,
                            int unused_opts_len) {
    pid_t pid;
    int parent_ptty;
    int child_ptty;
    struct sigaction intact;
    struct sigaction quitact;
    sigset_t blockset;
    sigset_t oldset;
    char child_devname[64];
    int rc = 0;

    LOG_ALWAYS_FATAL_IF(unused_opts != nullptr);
    LOG_ALWAYS_FATAL_IF(unused_opts_len != 0);

    rc = pthread_mutex_lock(&fd_mutex);
    if (rc) {
        ERROR("failed to lock signal_fd mutex\n");
        return rc;
    }

    parent_ptty = TEMP_FAILURE_RETRY(open("/dev/ptmx", O_RDWR | O_CLOEXEC));
    if (parent_ptty < 0) {
        ERROR("Cannot create parent ptty\n");
        pthread_mutex_unlock(&fd_mutex);
        return -1;
    }

    if (grantpt(parent_ptty) || unlockpt(parent_ptty) ||
        ptsname_r(parent_ptty, child_devname, sizeof(child_devname)) != 0) {
        ERROR("Problem with /dev/ptmx\n");
        close(parent_ptty);
        pthread_mutex_unlock(&fd_mutex);
        return -1;
    }

    child_ptty = TEMP_FAILURE_RETRY(open(child_devname, O_RDWR | O_CLOEXEC));
    if (child_ptty < 0) {
        ERROR("Cannot open child_ptty\n");
        close(parent_ptty);
        pthread_mutex_unlock(&fd_mutex);
        return -1;
    }

    sigemptyset(&blockset);
    sigaddset(&blockset, SIGINT);
    sigaddset(&blockset, SIGQUIT);
    pthread_sigmask(SIG_BLOCK, &blockset, &oldset);

    pid = fork();
    if (pid < 0) {
        close(child_ptty);
        ERROR("Failed to fork\n");
        rc = -1;
    } else if (pid == 0) {
        pthread_mutex_unlock(&fd_mutex);
        pthread_sigmask(SIG_SETMASK, &oldset, nullptr);
        close(parent_ptty);

        dup2(child_ptty, 1);
        dup2(child_ptty, 2);
        close(child_ptty);

        child(argc, argv);
        _exit(-1);
    } else {
        close(child_ptty);
        if (ignore_int_quit) {
            struct sigaction ignact;
            memset(&ignact, 0, sizeof(ignact));
            ignact.sa_handler = SIG_IGN;
            sigaction(SIGINT, &ignact, &intact);
            sigaction(SIGQUIT, &ignact, &quitact);
        }

        rc = parent(argv[0], parent_ptty, pid, status, log_target, abbreviated, file_path);

        if (ignore_int_quit) {
            sigaction(SIGINT, &intact, nullptr);
            sigaction(SIGQUIT, &quitact, nullptr);
        }
    }

    pthread_sigmask(SIG_SETMASK, &oldset, nullptr);
    close(parent_ptty);
    pthread_mutex_unlock(&fd_mutex);
    return rc;
}
