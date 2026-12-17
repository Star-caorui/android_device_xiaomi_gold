/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Copies the MITEE log ring buffer (drivers/tee/mitee/mitee_memlog.c) to
 * /data/vendor/mitee/mitee.log, behind a header holding the key the log is
 * encrypted with. Messages go to stdout like stock's, which init discards.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PROC_LOG "/proc/mitee_log"
#define PROC_KEY "/proc/mitee_log_key"
#define LOG_FILE "/data/vendor/mitee/mitee.log"
#define LAST_LOG_FILE "/data/vendor/mitee/last_mitee.log"

/* KEY_LENGTH in drivers/tee/mitee/mitee_memlog.h */
#define KEY_SIZE 345
#define HEADER_SIZE (5 + KEY_SIZE + 6)
#define READ_SIZE 4096
#define MAX_LOG_SIZE (4 * 1024 * 1024)
#define REOPEN_TRIES 5

static size_t log_size;

static void write_key(int log_fd) {
    char key[KEY_SIZE + 16];
    int key_fd;
    ssize_t n;

    key_fd = open(PROC_KEY, O_RDONLY | O_NONBLOCK);
    if (key_fd < 0) {
        puts("proc file not found!");
        return;
    }

    memset(key, 0, sizeof(key));
    n = read(key_fd, key, KEY_SIZE);
    if (n != KEY_SIZE) {
        printf("write key file error,%zd\n", n);
        close(key_fd);
        return;
    }
    close(key_fd);

    write(log_fd, "key:\n", 5);
    write(log_fd, key, KEY_SIZE);
    write(log_fd, "\nlog:\n", 6);
}

static int open_log(void) {
    return open(LOG_FILE, O_RDWR | O_CREAT | O_APPEND, 0644);
}

int main(void) {
    char buf[READ_SIZE];
    struct pollfd pfd;
    struct stat st;
    mode_t old_mask;
    int proc_fd, log_fd, i, ret;
    ssize_t n, written;

    memset(buf, 0, sizeof(buf));

    proc_fd = open(PROC_LOG, O_RDONLY | O_NONBLOCK);
    if (proc_fd < 0) {
        puts("proc file not found!");
        return -1;
    }

    /* Keep the log of the previous run. */
    memset(&st, 0, sizeof(st));
    if (stat(LOG_FILE, &st) >= 0 && st.st_size != -1 && rename(LOG_FILE, LAST_LOG_FILE) != 0) {
        printf("changes the name or location of a file failure, the errno:%d\n", errno);
        close(proc_fd);
        return -1;
    }

    old_mask = umask(033);
    log_fd = open_log();
    if (log_fd < 0) {
        puts("log file not found!");
        close(proc_fd);
        return -1;
    }
    umask(old_mask);

    write_key(log_fd);
    log_size = HEADER_SIZE;

    pfd.fd = proc_fd;
    pfd.events = POLLIN | POLLRDNORM;
    pfd.revents = 0;

    for (;;) {
        ret = poll(&pfd, 1, -1);
        if (ret == -1) {
            puts("poll error");
            continue;
        }
        if (ret == 0) {
            puts("poll timeout");
            continue;
        }
        printf("poll events %x\n", pfd.revents);
        if (pfd.revents != pfd.events) {
            continue;
        }

        puts("log is coming now");
        n = read(proc_fd, buf, sizeof(buf));
        if (n < 0) {
            puts("log read error");
            continue;
        }
        written = write(log_fd, buf, (size_t)n);
        if ((int)written != (int)n) {
            puts("log write error");
            continue;
        }

        log_size += (unsigned int)written;
        if (log_size <= MAX_LOG_SIZE) {
            continue;
        }

        /* Start a new file once this one passes 4 MiB. */
        close(log_fd);
        if (rename(LOG_FILE, LAST_LOG_FILE) != 0) {
            printf("changes the name or location of a file failure, the errno:%d\n", errno);
            close(proc_fd);
            return -1;
        }

        old_mask = umask(033);
        for (i = 0; i < REOPEN_TRIES; i++) {
            log_fd = open_log();
            if (log_fd >= 0) {
                break;
            }
            sleep(1);
        }
        umask(old_mask);
        if (log_fd < 0) {
            printf("switch log open error, retry=%d\n", REOPEN_TRIES);
            close(proc_fd);
            return -1;
        }

        write_key(log_fd);
        log_size = HEADER_SIZE;
    }
}
