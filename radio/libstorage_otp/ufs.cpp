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
#include <log/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "ufs.h"

#define TAG "[UFS] "

#define UFS_BLOCK_SIZE (4 * 1024)
#define UFS_OTP_REGION_SIZE_BYTE (1 * 1024 * 1024)
#define OTP_PARTITION_BLOCK_PATH "/dev/block/by-name/otp"
#define DEVICE_BLOCK_UNIT_SIZE (512)

static char wp_buffer[UFS_BLOCK_SIZE] = {0};

static unsigned long long ufs_get_region_size(void) {
    return UFS_OTP_REGION_SIZE_BYTE;
}

int ufs_block_read(struct otp* otp_device, char* buffer, unsigned long long start_blk,
                   unsigned long long blknr) {
    const char* path = OTP_PARTITION_BLOCK_PATH;
    int fd;
    int ret;

    OTP_LOG(TAG "%s, start_blk %lld, blknr %lld, buf %p\n", __func__, start_blk, blknr, buffer);

    if (!buffer || !otp_device) {
        OTP_LOG("%s: NULL parameter!\n", __func__);
        return -EINVAL;
    }

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        OTP_LOG("failed to open %s\n", path);
        return errno;
    }

    if (start_blk) {
        if (lseek64(fd, (off64_t)(start_blk * UFS_BLOCK_SIZE), SEEK_SET) < 0) {
            ret = errno;
            OTP_LOG("failed to seek %s to ofs %lld, ret %d\n", path, start_blk * UFS_BLOCK_SIZE,
                    ret);
            goto out_close_file;
        }
    }

    ret = (int)read(fd, buffer, (size_t)(blknr * UFS_BLOCK_SIZE));
    if (ret < 0) {
        OTP_LOG("failed to read %s, ret %d\n", path, ret);
    } else {
        ret = 0;
    }

out_close_file:
    close(fd);
    return ret;
}

static int ufs_block_write(struct otp* otp_device, char* buffer, unsigned long long start_blk,
                           unsigned long long blknr) {
    const char* path = OTP_PARTITION_BLOCK_PATH;
    int fd;
    int ret;

    OTP_LOG(TAG "%s, start_blk %lld, blknr %lld, buf %p\n", __func__, start_blk, blknr, buffer);

    if (!buffer || !otp_device) {
        OTP_LOG("%s: NULL parameter!\n", __func__);
        return -EINVAL;
    }

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG("failed to open %s\n", path);
        return errno;
    }

    if (start_blk) {
        if (lseek64(fd, (off64_t)(start_blk * UFS_BLOCK_SIZE), SEEK_SET) < 0) {
            ret = errno;
            OTP_LOG("failed to seek %s to ofs %lld, ret %d\n", path, start_blk * UFS_BLOCK_SIZE,
                    ret);
            goto out_close_file;
        }
    }

    ret = (int)write(fd, buffer, (size_t)(blknr * UFS_BLOCK_SIZE));
    if (ret < 0) {
        OTP_LOG("failed to read %s, ret %d\n", path, ret);
    } else {
        ret = 0;
    }

out_close_file:
    close(fd);
    return ret;
}

static int ufs_set_wp(unsigned int type, unsigned long long start_block) {
    const char* path = OTP_PARTITION_BLOCK_PATH;
    int fd;
    int ret;
    unsigned long long mark_blk;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG("failed to open %s\n", path);
        return errno;
    }

    if (type == WP_PERMANENT) {
        mark_blk = (UFS_OTP_REGION_SIZE_BYTE / UFS_BLOCK_SIZE) * MAX_USER_NUM;
        if (lseek64(fd, (off64_t)(mark_blk * UFS_BLOCK_SIZE), SEEK_SET) < 0) {
            ret = errno;
            OTP_LOG("failed to seek %s to ofs %lld, ret %d\n", path, mark_blk * UFS_BLOCK_SIZE,
                    ret);
            goto out_close_file;
        }

        OTP_LOG("%s start_block: %llu, mark_blk: %llu\n", __func__, start_block, mark_blk);

        memset(wp_buffer, 0, UFS_BLOCK_SIZE);
        memcpy(wp_buffer, "LOCK", 4);

        ret = (int)write(fd, wp_buffer, UFS_BLOCK_SIZE);
        if (ret < 0) {
            OTP_LOG("failed to read %s, ret %d\n", path, ret);
        } else {
            ret = 0;
        }
    } else {
        ret = -EINVAL;
    }

out_close_file:
    close(fd);
    return ret;
}

int ufs_otp_lock(struct otp* otp_device, unsigned int type, unsigned long long start_block,
                 unsigned long long group_count, unsigned long long wp_grp_size) {
    int ret = 0;

    if (!otp_device) {
        OTP_LOG("%s: NULL parameter!\n", __func__);
        return -EINVAL;
    }

    OTP_LOG(TAG "ufs_otp_lock: group_count %lld, wp_grp_size %lld\n", group_count, wp_grp_size);

    switch (type) {
        case WP_TEMPORARY:
            OTP_LOG(TAG "Tpye WP_TEMPORARY is not supported!\n");
            break;
        case WP_POWER_ON:
            OTP_LOG(TAG "Tpye WP_POWER_ON is not supported!\n");
            break;
        case WP_PERMANENT:
            OTP_LOG(TAG "Tpye is WP_PERMANENT\n");
            ret = ufs_set_wp(type, start_block);
            if (ret) {
                OTP_LOG(TAG "%s error\n", __func__);
                return -EINVAL;
            }
            break;
        default:
            OTP_LOG(TAG "wp type is invalid\n");
            break;
    }

    return 0;
}

int ufs_otp_unlock(struct otp* otp_device, unsigned long long start_block,
                   unsigned long long group_count, unsigned long long wp_grp_size) {
    if (!otp_device) {
        OTP_LOG("%s: NULL parameter!\n", __func__);
        return -EINVAL;
    }

    OTP_LOG(TAG "ufs_otp_unlock: start_block %lld group_count %lld, wp_grp_size %lld\n",
            start_block, group_count, wp_grp_size);
    OTP_LOG("OTP Unlock is not supported!\n");
    return 0;
}

int ufs_otp_get_status(struct otp* otp_device, unsigned long long start_block,
                       unsigned long long group_count, unsigned int* status, unsigned int* type) {
    if (!otp_device) {
        OTP_LOG("%s: NULL parameter!\n", __func__);
        return -EINVAL;
    }
    if (!status) {
        OTP_LOG("%s: NULL status!\n", __func__);
        return -EINVAL;
    }
    if (!type) {
        OTP_LOG("%s: NULL type!\n", __func__);
        return -EINVAL;
    }

    OTP_LOG(TAG "ufs_otp_get_status: start_block %lld, group_count %lld\n", start_block,
            group_count);
    OTP_LOG("OTP Get Status is not supported!\n");
    return 0;
}

int ufs_storage_init(struct otp* otp_device) {
    FILE* fp = NULL;
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;
    char buffer[256] = {0};
    char* otp_start_path = NULL;
    char* otp_size_path = NULL;
    char otp_block_name[129] = {0};
    char* path_buffer = NULL;
    size_t path_alloc_len = 0;
    int region_cnt;
    ssize_t link_len;
    int scan_ret, n, ret = 0;

    otp_device->block_read = ufs_block_read;
    otp_device->block_write = ufs_block_write;
    otp_device->lock = ufs_otp_lock;
    otp_device->unlock = ufs_otp_unlock;
    otp_device->get_status = ufs_otp_get_status;
    otp_device->read = NULL;
    otp_device->write = NULL;

    link_len = readlink(OTP_PARTITION_BLOCK_PATH, otp_device->otp_blk_path, PATH_MAX - 1);
    if (link_len < 0) {
        OTP_LOG("failed to get link %s\n", OTP_PARTITION_BLOCK_PATH);
        ret = errno;
        goto out;
    }
    otp_device->otp_blk_path[link_len] = '\0';

    otp_device->wp_grp_size = ufs_get_region_size();
    if (!otp_device->wp_grp_size) {
        OTP_LOG(TAG "ufs_get_region_size failed\n");
        ret = -EINVAL;
        goto out;
    }

    path_buffer = (char*)calloc(1, PATH_MAX);
    if (!path_buffer) {
        OTP_LOG(TAG "fail to alloc path_buffer, size = %d\n", PATH_MAX);
        ret = -EINVAL;
        goto out;
    }

    scan_ret = sscanf(otp_device->otp_blk_path, "/dev/block/%128s", otp_block_name);
    if (scan_ret != 1) {
        OTP_LOG(TAG "fail sscanf, err = %d\n", scan_ret);
        ret = -EINVAL;
        goto out;
    }

    n = snprintf(path_buffer, PATH_MAX, "/sys/block/sdc/%s", otp_block_name);
    if (n < 0 || n >= PATH_MAX) {
        OTP_LOG(TAG "fail snprintf, err = %d\n", n);
        ret = -EINVAL;
        goto out;
    }

    path_alloc_len = strlen(path_buffer) + 8;
    otp_start_path = (char*)calloc(1, path_alloc_len);
    otp_size_path = (char*)calloc(1, path_alloc_len);
    if (!otp_start_path || !otp_size_path) {
        OTP_LOG(TAG "fail to allocate memory\n");
        ret = -EINVAL;
        goto out;
    }
    snprintf(otp_start_path, path_alloc_len, "%s/start", path_buffer);
    snprintf(otp_size_path, path_alloc_len, "%s/size", path_buffer);

    OTP_LOG(TAG "Device info: block device path: %s. sysfs start path: %s\n",
            otp_device->otp_blk_path, otp_start_path);

    memset(buffer, 0, sizeof(buffer));
    fp = fopen(otp_start_path, "r");
    if (!fp) {
        OTP_LOG(TAG "Open file failed\n");
        ret = errno;
        goto out;
    }
    if (fgets(buffer, sizeof(buffer), fp)) {
        otp_start = strtoul(buffer, NULL, 0);
    } else {
        OTP_LOG(TAG "get otp start fialed \n");
        ret = errno;
        goto out;
    }
    fclose(fp);
    fp = NULL;

    memset(buffer, 0, sizeof(buffer));
    fp = fopen(otp_size_path, "r");
    if (!fp) {
        OTP_LOG(TAG "Open file failed\n");
        ret = errno;
        goto out;
    }
    if (fgets(buffer, sizeof(buffer), fp)) {
        otp_size = strtoul(buffer, NULL, 0);
    } else {
        OTP_LOG(TAG "get otp size fialed \n");
        ret = errno;
        goto out;
    }
    fclose(fp);
    fp = NULL;

    otp_device->blk_sz = UFS_BLOCK_SIZE;
    otp_device->otp_start = 0;
    otp_device->partition_start = 0;

    otp_start = otp_start * DEVICE_BLOCK_UNIT_SIZE;
    OTP_LOG(TAG "init: otp_start (original) %lld (blk %lld)\n", otp_start,
            otp_start / otp_device->blk_sz);

    otp_size = otp_size * DEVICE_BLOCK_UNIT_SIZE;
    otp_device->otp_size = otp_size;
    OTP_LOG(TAG "init: otp_size (original) %lld\n", otp_device->otp_size);

    if (otp_start % UFS_BLOCK_SIZE) {
        otp_device->otp_start += (UFS_BLOCK_SIZE - otp_start % UFS_BLOCK_SIZE);
        if (otp_device->otp_start > otp_size) {
            OTP_LOG(TAG "Invalid otp partition, otp_start: 0x%llx, size: 0x%llx\n", otp_start,
                    otp_size);
            ret = -ENOSPC;
            goto out;
        }
        otp_device->otp_size -= (UFS_BLOCK_SIZE - otp_start % UFS_BLOCK_SIZE);
    }

    region_cnt = (int)(otp_device->otp_size / otp_device->wp_grp_size);
    if (otp_device->otp_size % otp_device->wp_grp_size == 0) {
        if (region_cnt <= 1) {
            OTP_LOG(TAG "UFS otp partition size is too small \n");
            OTP_LOG(TAG "Please make sure size at least %lld bytes \n",
                    otp_device->wp_grp_size + 4);
            ret = -ENOSPC;
            goto out;
        }
        region_cnt--;
        otp_device->otp_size = (unsigned long long)region_cnt * otp_device->wp_grp_size;
    }

    OTP_LOG(TAG "init: blk_sz %lld\n", otp_device->blk_sz);
    OTP_LOG(TAG "init: otp_start %lld (blk %lld)\n", otp_device->otp_start,
            otp_device->otp_start / otp_device->blk_sz);
    OTP_LOG(TAG "init: otp_size %lld (%lld blks)\n", otp_device->otp_size,
            otp_device->otp_size / otp_device->blk_sz);
    OTP_LOG(TAG "init: wp_grp_size %lld (%lld blks)\n", otp_device->wp_grp_size,
            otp_device->wp_grp_size / otp_device->blk_sz);
    OTP_LOG(TAG "init: region_cnt %d\n", region_cnt);

out:
    if (fp) fclose(fp);
    if (path_buffer) free(path_buffer);
    if (otp_start_path) free(otp_start_path);
    if (otp_size_path) free(otp_size_path);
    return ret;
}
