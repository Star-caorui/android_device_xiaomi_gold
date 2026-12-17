/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "NVRAM"

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

#include <log/log.h>

namespace {

constexpr char kBootModePath[] = "/sys/class/BOOT/BOOT/boot/boot_mode";

}  // namespace

extern "C" {

// Neither is called by anything on gold; stock exports both as weak symbols that return 0.
__attribute__((weak, visibility("default"))) int sec_nvram_enc(void* /* meta_ctx */) {
    return 0;
}

__attribute__((weak, visibility("default"))) int sec_nvram_dec(void* /* meta_ctx */) {
    return 0;
}

// gold has no write-protected NVRAM files. Like stock, this still reads the boot mode before
// granting access, and grants access whatever it reads.
__attribute__((visibility("default"))) bool NVM_CheckWritePermission(bool /* is_read */,
                                                                     int /* file_lid */) {
    char boot_mode[20] = {};
    int fd = open(kBootModePath, O_RDONLY);
    if (fd < 0) {
        ALOGD("fail to open %s: ", kBootModePath);
        perror("");
        return true;
    }
    if (read(fd, boot_mode, 3) == 0) {
        ALOGD("fail to read %s", kBootModePath);
        perror("");
    }
    close(fd);
    return true;
}

// No NVRAM file is encrypted on gold.
__attribute__((visibility("default"))) bool NVM_Enc_Dnc_File(int /* file_lid */, bool /* is_enc */) {
    return true;
}

}  // extern "C"
