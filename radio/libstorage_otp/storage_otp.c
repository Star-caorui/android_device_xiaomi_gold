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
#include <fcntl.h>
#include <linux/major.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "storage_otp.h"

#define BOOTDEV_NAND (0)
#define BOOTDEV_SDMMC (1)
#define BOOTDEV_UFS (2)

struct tag_bootmode {
    uint32_t size;
    uint32_t tag;
    uint32_t bootmode;
    uint32_t boottype;
    uint32_t reserved[4];
};

static int get_boot_type(void) {
    char ver_buf[256] = {0};
    int major = 0, minor = 0;
    int fd = open("/proc/version", O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, ver_buf, sizeof(ver_buf) - 1);
        close(fd);
        if (n > 0) {
            ver_buf[n] = '\0';
            if (sscanf(ver_buf, "Linux version %d.%d", &major, &minor) != 2) {
                OTP_LOG("could not read kernel version\n");
            }
        }
    }

    if (major == 4 && minor < 19) {
        char boot_type[4] = {'0'};
        fd = open("/sys/class/BOOT/BOOT/boot/boot_type", O_RDONLY);
        if (fd < 0) {
            OTP_LOG("fail to open: %s\n", "/sys/class/BOOT/BOOT/boot/boot_type");
            return -1;
        }
        ssize_t s = read(fd, boot_type, sizeof(boot_type) - 1);
        close(fd);
        if (s <= 0) {
            OTP_LOG("could not read boot type sys file\n");
            return -1;
        }
        boot_type[s] = '\0';
        return atoi(boot_type);
    }

    struct tag_bootmode tag;
    memset(&tag, 0, sizeof(tag));
    fd = open("/proc/device-tree/chosen/atag,boot", O_RDONLY);
    if (fd < 0) {
        OTP_LOG("fail to open: %s\n", "/proc/device-tree/chosen/atag,boot");
        return -1;
    }
    ssize_t s = read(fd, &tag, sizeof(tag));
    close(fd);
    if (s < (ssize_t)(4 * sizeof(uint32_t))) {
        OTP_LOG("could not read boot type\n");
        return -1;
    }
    OTP_LOG("read boot type = %d\n", (int)tag.boottype);
    return (int)tag.boottype;
}

static int otp_init(struct otp* otp_device, unsigned int user_id) {
    int ret = 0;
    unsigned int i = 0;
    int mt_boot_type = get_boot_type();

    if (mt_boot_type == BOOTDEV_UFS) {
        ret = ufs_storage_init(otp_device);
    } else {
        ret = emmc_storage_init(otp_device);
    }

    if (ret) return -EINVAL;
    if (otp_device->wp_grp_size == 0 || otp_device->blk_sz == 0) return -EINVAL;

    otp_device->max_user_num = (unsigned int)(otp_device->otp_size / otp_device->wp_grp_size);

    if (otp_device->max_user_num < MAX_USER_NUM) {
        OTP_LOG("OTP partition have no enough space to support %d users\n", MAX_USER_NUM);
        return -EINVAL;
    }
    OTP_LOG("Device support %u group, OTP use %d group\n", otp_device->max_user_num, MAX_USER_NUM);
    otp_device->max_user_num = MAX_USER_NUM;

    if (user_id >= MAX_USER_NUM) {
        OTP_LOG("user id is beyond max user: %d\n", MAX_USER_NUM);
        return -EINVAL;
    }
    OTP_LOG("otp parition start(block) is 0x%llx, size(block) is 0x%llx\n",
            otp_device->partition_start / otp_device->blk_sz,
            otp_device->otp_size / otp_device->blk_sz);

    for (i = 0; i < otp_device->max_user_num; i++) {
        otp_device->region[i].size = otp_device->wp_grp_size;
        otp_device->region[i].start = otp_device->otp_start + i * otp_device->region[i].size;
        otp_device->region[i].user_id = i;
    }
    otp_device->current_user_id = user_id;
    OTP_LOG("user%u start(block) is 0x%llx, size(block) is 0x%llx\n", user_id,
            otp_device->region[user_id].start / otp_device->blk_sz,
            otp_device->region[user_id].size / otp_device->blk_sz);

    return 0;
}

struct otp* otp_open(unsigned int user_id) {
    struct otp* device = (struct otp*)malloc(sizeof(struct otp));
    if (NULL == device) {
        perror("malloc otp device failed\n");
        return NULL;
    }
    memset(device, 0, sizeof(struct otp));
    if (otp_init(device, user_id) < 0) {
        OTP_LOG("storage otp device init failed\n");
        free(device);
        return NULL;
    }
    return device;
}

void otp_close(struct otp* otp_device) {
    free(otp_device);
}

int otp_get_region(struct otp* otp_device, unsigned long long* start, unsigned long long* size) {
    unsigned int i;
    unsigned int current_user_id = otp_device->current_user_id;

    for (i = 0; i < MAX_USER_NUM; i++) {
        if (current_user_id == otp_device->region[i].user_id) {
            *start = otp_device->region[i].start;
            *size = otp_device->region[i].size;
            break;
        }
    }

    if (i == MAX_USER_NUM) {
        OTP_LOG("Can't find current otp region\n");
        return -EINVAL;
    }

    return 0;
}

int otp_ops_read_write(unsigned int type, struct otp* otp_device, char* buffer,
                       unsigned long long offset, unsigned long long size) {
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;
    unsigned long long otp_start_block;
    unsigned long long otp_size_block;
    unsigned int offset_block;
    unsigned int block_number;
    char* buffer_tmp = NULL;
    unsigned long long offset_tmp;
    unsigned long long size_tmp;
    int ret = 0;

    if (!buffer || !otp_device || otp_device->blk_sz == 0) {
        OTP_LOG("input buffer is NULL!\n");
        return -EINVAL;
    }

    if (!otp_device->block_write || !otp_device->block_read) {
        OTP_LOG("otp_device->block_write/read is NULL!\n");
        return -EINVAL;
    }

    offset_tmp = offset;
    size_tmp = size;

    if (offset % otp_device->blk_sz) {
        OTP_LOG("byte offset is not divisible by %llu\n", otp_device->blk_sz);
        offset_tmp = offset - (offset % otp_device->blk_sz);
        size_tmp = size + (offset % otp_device->blk_sz);
    }
    if (size_tmp % otp_device->blk_sz) {
        size_tmp += (otp_device->blk_sz - (size_tmp % otp_device->blk_sz));
    }

    if ((size_tmp % otp_device->blk_sz) || (offset_tmp % otp_device->blk_sz)) {
        printf("parameter error, size_tmp %llu offset_tmp %llu\n", size_tmp, offset_tmp);
        return -1;
    }

    buffer_tmp = (char*)malloc((size_t)size_tmp);
    if (!buffer_tmp) {
        OTP_LOG("alloc temp buffer fail!\n");
        return -ENOMEM;
    }
    memset(buffer_tmp, 0, (size_t)size_tmp);

    offset_block = (unsigned int)(offset_tmp / otp_device->blk_sz);
    block_number = (unsigned int)(size_tmp / otp_device->blk_sz);

    otp_get_region(otp_device, &otp_start, &otp_size);

    otp_start_block = otp_start / otp_device->blk_sz;
    otp_size_block = otp_size / otp_device->blk_sz;

    if (otp_start_block != 0) {
        if ((unsigned long long)offset_block + block_number >= otp_size_block) {
            OTP_LOG("%s size or offset exceed otp region!\n", __func__);
            free(buffer_tmp);
            return -EINVAL;
        }
    }

    if (!type) {
        if (otp_device->write != NULL) {
            ret = (int)otp_device->write(otp_device, buffer,
                                         otp_start - otp_device->partition_start + offset, size);
        } else {
            if (offset % otp_device->blk_sz || size % otp_device->blk_sz) {
                ret = otp_device->block_read(otp_device, buffer_tmp, otp_start_block + offset_block,
                                             block_number);
            }
            memcpy(buffer_tmp + (offset % otp_device->blk_sz), buffer, (size_t)size);
            ret = otp_device->block_write(otp_device, buffer_tmp, otp_start_block + offset_block,
                                          block_number);
        }
    } else {
        if (otp_device->read != NULL) {
            ret = otp_device->read(otp_device, buffer,
                                   otp_start - otp_device->partition_start + offset, size);
        } else {
            ret = otp_device->block_read(otp_device, buffer_tmp, otp_start_block + offset_block,
                                         block_number);
            memcpy(buffer, buffer_tmp + (offset % otp_device->blk_sz), (size_t)size);
        }
    }
    free(buffer_tmp);
    return ret;
}

int otp_read(struct otp* otp_device, char* buffer, unsigned long long offset,
             unsigned long long size) {
    if ((NULL == otp_device) || (NULL == buffer)) {
        OTP_LOG("NULL parameter\n");
        return -EINVAL;
    }
    OTP_LOG("%s offset %llu, size %llu\n", __func__, offset, size);
    return otp_ops_read_write(1, otp_device, buffer, offset, size);
}

unsigned int otp_write(struct otp* otp_device, char* buffer, unsigned long long offset,
                       unsigned long long size) {
    unsigned int status = 0;
    unsigned int type = 0;

    if ((NULL == otp_device) || (NULL == buffer)) {
        OTP_LOG("NULL parameter\n");
        return (unsigned int)-EINVAL;
    }

    otp_get_status(otp_device, &status, &type);
    if (status) {
        OTP_LOG("Region has already been locked, type is %u\n", type);
        return (unsigned int)-EINVAL;
    }
    OTP_LOG("%s offset %llu, size %llu\n", __func__, offset, size);
    return (unsigned int)otp_ops_read_write(0, otp_device, buffer, offset, size);
}

int otp_lock(struct otp* otp_device, unsigned int type) {
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;
    unsigned long long otp_start_block;
    unsigned long long otp_size_block;
    unsigned int wp_group_count;

    if (NULL == otp_device) {
        OTP_LOG("NULL parameter\n");
        return -EINVAL;
    }
    if (type == WP_TEMPORARY) {
        OTP_LOG("Don't Support Temporary Lock\n");
        return -EINVAL;
    }

    OTP_LOG("%s parameter: %u\n", __func__, type);

    otp_get_region(otp_device, &otp_start, &otp_size);

    otp_start_block = otp_start / otp_device->blk_sz;
    otp_size_block = otp_size / otp_device->blk_sz;
    wp_group_count = (unsigned int)(otp_size_block / (otp_device->wp_grp_size / 512));
    OTP_LOG("%s otp_start_block: %llu\n", __func__, otp_start_block);

    if (otp_device->lock) {
        return otp_device->lock(otp_device, type, otp_start_block, wp_group_count,
                                otp_device->wp_grp_size);
    }
    return -EINVAL;
}

int otp_unlock(struct otp* otp_device) {
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;
    unsigned long long otp_start_block;
    unsigned long long otp_size_block;
    unsigned int wp_group_count;

    if (NULL == otp_device) {
        OTP_LOG("NULL parameter\n");
        return -EINVAL;
    }

    OTP_LOG("%s\n", __func__);

    otp_get_region(otp_device, &otp_start, &otp_size);

    otp_start_block = otp_start / otp_device->blk_sz;
    otp_size_block = otp_size / otp_device->blk_sz;
    wp_group_count = (unsigned int)(otp_size_block / (otp_device->wp_grp_size / 512));

    if (otp_device->unlock) {
        return otp_device->unlock(otp_device, otp_start_block, wp_group_count,
                                  otp_device->wp_grp_size);
    }
    return -EINVAL;
}

int otp_get_status(struct otp* otp_device, unsigned int* status, unsigned int* type) {
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;
    unsigned long long otp_start_block;
    unsigned long long otp_size_block;
    unsigned int wp_group_count;

    if ((NULL == otp_device) || (NULL == status) || (NULL == type)) {
        OTP_LOG("NULL parameter\n");
        return -EINVAL;
    }

    OTP_LOG("%s\n", __func__);

    otp_get_region(otp_device, &otp_start, &otp_size);

    otp_start_block = otp_start / otp_device->blk_sz;
    otp_size_block = otp_size / otp_device->blk_sz;
    wp_group_count = (unsigned int)(otp_size_block / (otp_device->wp_grp_size / 512));

    if (otp_device->get_status) {
        return otp_device->get_status(otp_device, otp_start_block, wp_group_count, status, type);
    }
    return -EINVAL;
}

unsigned long long otp_get_size(struct otp* otp_device) {
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;

    if (NULL == otp_device) {
        OTP_LOG("NULL parameter\n");
        return (unsigned long long)-EINVAL;
    }

    OTP_LOG("%s\n", __func__);
    otp_get_region(otp_device, &otp_start, &otp_size);
    return otp_size;
}

unsigned int otp_get_libversion_if_legacy(void) {
    FILE* fp = fopen("/dev/otp", "r");
    if (fp) {
        OTP_LOG("/dev/otp is existed, legacy version.\n");
        fclose(fp);
        return 1;
    }
    OTP_LOG("/dev/otp is not existed, not legacy version.\n");
    return 0;
}

unsigned int otp_get_libversion(void) {
    struct utsname testbuff;
    memset(&testbuff, 0, sizeof(testbuff));

    if (uname(&testbuff) < 0) {
        OTP_LOG("get kernel version failed\n");
    } else {
        OTP_LOG("Kernel version: %s\n", testbuff.release);
    }

    if (testbuff.release[0] < '4') {
        return 0;
    }
    return otp_get_libversion_if_legacy() ? 0 : 1;
}
