/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <android/log.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define LOG_TAG "MTK_FG_FUEL"
#define FGAUGE_LIB_PATH "/vendor/lib64/libfgauge_gm30.so"
#define FGAUGE_ENTRY_SYMBOL "libfgauge_setup"

enum {
    FGDLOG_TYPE_ANDROID = 1,
    FGDLOG_TYPE_KMSG = 2,
};

static const int fgdlog_type = FGDLOG_TYPE_KMSG;
static int fgdlog_level = 3;
static int fgdlog_fd = -1;

static void fgdlog_init(void) {
    if (fgdlog_fd >= 0) {
        return;
    }

    fgdlog_fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
}

static void fgdlog_set_level(int level) {
    fgdlog_level = level;
}

static void fgdlog_exit(void) {
    if (fgdlog_fd >= 0) {
        close(fgdlog_fd);
        fgdlog_fd = -1;
    }
}

__attribute__((format(printf, 2, 3))) static void fgdlog_write(int level, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    int len;

    if (level > fgdlog_level) {
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
                            "log level too low, fgdlog_level = %d\n", fgdlog_level);
        return;
    }

    if (fgdlog_fd < 0) {
        __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "fd < 0, init first!\n");
        fgdlog_init();
        if (fgdlog_fd < 0) {
            __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "init failed, return!\n");
            return;
        }
    }

    memset(buf, 0, sizeof(buf));
    va_start(ap, fmt);
    len = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';

    if (len >= 0) {
        ssize_t written = write(fgdlog_fd, buf, strlen(buf));
        (void)written;
    }
}

#define FGD_LOG_MSG(fmt, arg)                                               \
    do {                                                                    \
        if (fgdlog_type == FGDLOG_TYPE_ANDROID) {                           \
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, fmt "\n", arg);  \
        } else if (fgdlog_type == FGDLOG_TYPE_KMSG) {                       \
            fgdlog_write(5, "<5>" LOG_TAG ": " fmt "\n", arg);              \
        }                                                                   \
    } while (0)

int main(void) {
    void* handle = NULL;
    void (*setup_fn)(void) = NULL;

    fgdlog_init();
    fgdlog_set_level(6);

    handle = dlopen(FGAUGE_LIB_PATH, RTLD_NOW);
    FGD_LOG_MSG("load library: %s ", FGAUGE_LIB_PATH);
    if (handle == NULL) {
        const char* err = dlerror();
        FGD_LOG_MSG("Can't load library: %s", err ? err : "unknown error");
        fgdlog_exit();
        return 0;
    }

    setup_fn = (void (*)(void))dlsym(handle, FGAUGE_ENTRY_SYMBOL);
    if (setup_fn == NULL) {
        const char* err = dlerror();
        FGD_LOG_MSG("load 'libfgauge_setup' error: %s", err ? err : "unknown error");
        dlclose(handle);
        fgdlog_exit();
        return 0;
    }

    setup_fn();
    dlclose(handle);
    fgdlog_exit();
    return 0;
}
