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

#include "emmc.h"

#define TAG "[emmc] "

#define EMMC_BLOCK_SIZE 512
#define WP_GRP_SIZE_PATH "/sys/class/mmc_host/mmc0/mmc0:0001/wp_grp_size"
#define OTP_BLOCK_PATH "/dev/block/by-name/otp"

static unsigned long long get_wp_grp_size(const char* wp_grp_size_path) {
    FILE* fp;
    unsigned long long size = 0;
    char buffer[256] = {0};

    fp = fopen(wp_grp_size_path, "r");
    if (!fp) {
        OTP_LOG(TAG "Open file failed\n");
        return 0;
    }
    if (fgets(buffer, sizeof(buffer), fp)) {
        size = strtoul(buffer, NULL, 0) / 512;
    }
    fclose(fp);
    return size;
}

int emmc_block_read(struct otp* otp_device, char* buffer, unsigned long long blk_offset,
                    unsigned long long blknr) {
    const char* path = OTP_BLOCK_PATH;
    int fd = 0;
    unsigned int blksz = (unsigned int)otp_device->blk_sz;

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open\n");
        return -1;
    }

    if (lseek(fd, (off_t)(blk_offset * blksz), SEEK_SET) < 0) {
        int err = errno;
        close(fd);
        OTP_LOG(TAG "otp lseek error\n");
        return err;
    }

    if (read(fd, buffer, (size_t)(blknr * blksz)) < 0) {
        int err = errno;
        OTP_LOG(TAG "otp read data error\n");
        close(fd);
        return err;
    }

    close(fd);
    return 0;
}

static int emmc_block_write(struct otp* otp_device, char* buffer, unsigned long long blk_offset,
                            unsigned long long blknr) {
    const char* path = OTP_BLOCK_PATH;
    int fd = 0;
    unsigned int blksz = (unsigned int)otp_device->blk_sz;

    fd = open(path, O_WRONLY);
    if (fd < 0) {
        OTP_LOG(TAG "Open otp block device failed\n");
        return errno;
    }

    if (lseek(fd, (off_t)(blk_offset * blksz), SEEK_SET) < 0) {
        int err = errno;
        close(fd);
        OTP_LOG(TAG "otp lseek error\n");
        return err;
    }

    ssize_t written = write(fd, buffer, (size_t)(blknr * blksz));
    if (written != (ssize_t)(blknr * 512)) {
        int err = errno;
        OTP_LOG(TAG "otp write data error, write size\n");
        close(fd);
        return err;
    }

    close(fd);
    return 0;
}

static int emmc_set_usr_wp(unsigned char wp) {
    const char* path = OTP_BLOCK_PATH;
    struct mmc_ioc_cmd idata;
    int fd, ret;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open %s\n", path);
        return errno;
    }

    memset(&idata, 0, sizeof(idata));
    idata.opcode = MMC_SWITCH;
    idata.arg = (MMC_SWITCH_MODE_SET_BITS << 24) | (EXT_CSD_USR_WP << 16) | (wp << 8) |
                EXT_CSD_CMD_SET_NORMAL;
    idata.flags = MMC_RSP_SPI_R1B | MMC_RSP_R1B | MMC_CMD_AC;
    idata.write_flag = 1;
    ret = ioctl(fd, MMC_IOC_CMD, &idata);

    close(fd);
    return ret;
}

static int emmc_clr_usr_wp(void) {
    const char* path = OTP_BLOCK_PATH;
    struct mmc_ioc_cmd idata;
    int fd, ret;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open %s\n", path);
        return errno;
    }

    memset(&idata, 0, sizeof(idata));
    idata.opcode = MMC_SWITCH;
    idata.arg = (MMC_SWITCH_MODE_CLEAR_BITS << 24) | (EXT_CSD_USR_WP << 16) |
                ((EXT_CSD_USR_WP_EN_PERM_WP | EXT_CSD_USR_WP_EN_PWR_WP) << 8) |
                EXT_CSD_CMD_SET_NORMAL;
    idata.flags = MMC_RSP_SPI_R1B | MMC_RSP_R1B | MMC_CMD_AC;
    idata.write_flag = 1;
    ret = ioctl(fd, MMC_IOC_CMD, &idata);

    close(fd);
    return ret;
}

static int emmc_set_write_protect(unsigned int blknr) {
    const char* path = OTP_BLOCK_PATH;
    struct mmc_ioc_cmd idata;
    int fd, ret = 0;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open %s\n", path);
        return errno;
    }
    memset(&idata, 0, sizeof(idata));
    idata.opcode = MMC_SET_WRITE_PROT;
    idata.arg = blknr;
    idata.flags = MMC_RSP_SPI_R1B | MMC_RSP_R1B | MMC_CMD_AC;
    idata.write_flag = 1;
    ret = ioctl(fd, MMC_IOC_CMD, &idata);

    close(fd);
    return ret;
}

static int emmc_clear_write_protect(unsigned int blknr) {
    const char* path = OTP_BLOCK_PATH;
    struct mmc_ioc_cmd idata;
    int fd, ret = 0;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open %s\n", path);
        return errno;
    }
    memset(&idata, 0, sizeof(idata));
    idata.opcode = MMC_CLR_WRITE_PROT;
    idata.arg = blknr;
    idata.flags = MMC_RSP_SPI_R1B | MMC_RSP_R1B | MMC_CMD_AC;
    idata.write_flag = 1;
    ret = ioctl(fd, MMC_IOC_CMD, &idata);

    close(fd);
    return ret;
}

static int emmc_get_write_protect_status(unsigned int blknr, unsigned int* wp_status) {
    const char* path = OTP_BLOCK_PATH;
    struct mmc_ioc_cmd idata;
    int fd, ret = 0;
    unsigned int status = 0;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open %s\n", path);
        return errno;
    }
    memset(&idata, 0, sizeof(idata));
    idata.opcode = MMC_SEND_WRITE_PROT;
    idata.arg = blknr;
    idata.flags = MMC_RSP_SPI_R1 | MMC_RSP_R1 | MMC_CMD_ADTC;
    idata.blocks = 1;
    idata.blksz = 4;
    idata.write_flag = 0;
    mmc_ioc_cmd_set_data(idata, &status);
    ret = ioctl(fd, MMC_IOC_CMD, &idata);
    if (ret) {
        OTP_LOG(TAG "ioctl MMC_SEND_WRITE_PROT error %d\n", ret);
        close(fd);
        return -1;
    }
    *wp_status = (status >> 24) & 0x01;

    close(fd);
    return ret;
}

static int emmc_get_write_protect_type(unsigned int blknr, unsigned int* wp_type) {
    const char* path = OTP_BLOCK_PATH;
    struct mmc_ioc_cmd idata;
    int fd, ret = 0;
    unsigned int type[2] = {0, 0};
    unsigned int type_for_blknr = 0;

    fd = open(path, O_RDWR);
    if (fd < 0) {
        OTP_LOG(TAG "failed to open %s\n", path);
        return errno;
    }
    memset(&idata, 0, sizeof(idata));
    idata.opcode = MMC_SEND_WRITE_PROT_TYPE;
    idata.arg = blknr;
    idata.flags = MMC_RSP_SPI_R1 | MMC_RSP_R1 | MMC_CMD_ADTC;
    idata.blocks = 1;
    idata.blksz = 8;
    idata.write_flag = 0;
    mmc_ioc_cmd_set_data(idata, type);
    ret = ioctl(fd, MMC_IOC_CMD, &idata);
    if (ret) {
        OTP_LOG(TAG "ioctl MMC_SEND_WRITE_PROT_TYPE error %d\n", ret);
        close(fd);
        return -1;
    }

    type_for_blknr = (type[1] >> 24) & 0x03;

    if (type_for_blknr == 0x1) {
        *wp_type = WP_TEMPORARY;
    } else if (type_for_blknr == 0x2) {
        *wp_type = WP_POWER_ON;
    } else if (type_for_blknr == 0x3) {
        *wp_type = WP_PERMANENT;
    } else {
        *wp_type = WP_DISABLE;
    }

    close(fd);
    return ret;
}

int emmc_otp_lock(struct otp* otp_device, unsigned int type, unsigned long long start_block,
                  unsigned long long group_count, unsigned long long wp_grp_size) {
    unsigned int i;
    int ret = 0;

    if (!otp_device) {
        OTP_LOG("NULL parameter!\n");
        return -EINVAL;
    }

    ret = emmc_clr_usr_wp();
    if (ret) {
        OTP_LOG(TAG "%s error\n", __func__);
        return -EINVAL;
    }

    switch (type) {
        case WP_TEMPORARY:
            OTP_LOG(TAG "Type is WP_TEMPORARY\n");
            break;
        case WP_POWER_ON:
            OTP_LOG(TAG "Type is WP_POWER_ON\n");
            ret = emmc_set_usr_wp(EXT_CSD_USR_WP_EN_PWR_WP);
            if (ret) {
                OTP_LOG(TAG "%s error\n", __func__);
                return -EINVAL;
            }
            break;
        case WP_PERMANENT:
            OTP_LOG(TAG "Type is WP_PERMANENT\n");
            OTP_LOG("not defined MTK_EMMC_SUPPORT_OTP_FOR_CUSTOMER \n");
            break;
        default:
            OTP_LOG(TAG "wp type is invalid\n");
            break;
    }

    for (i = 0; i < group_count; i++) {
        ret = emmc_set_write_protect((unsigned int)(start_block + (i * wp_grp_size)));
        OTP_LOG(TAG "set WP at %llx\n", start_block + (i * wp_grp_size));
        if (ret) {
            OTP_LOG(TAG "%s error\n", __func__);
            return -EINVAL;
        }
    }

    ret = emmc_clr_usr_wp();
    if (ret) {
        OTP_LOG(TAG "%s error\n", __func__);
        return -EINVAL;
    }

    return 0;
}

int emmc_otp_unlock(struct otp* otp_device, unsigned long long start_block,
                    unsigned long long group_count, unsigned long long wp_grp_size) {
    unsigned int i;
    int ret = 0;

    if (!otp_device) {
        OTP_LOG("NULL parameter!\n");
        return -EINVAL;
    }

    for (i = 0; i < group_count; i++) {
        ret = emmc_clear_write_protect((unsigned int)(start_block + (i * wp_grp_size)));
        OTP_LOG(TAG "clear WP at %llx\n", start_block + (i * wp_grp_size));
        if (ret) {
            OTP_LOG(TAG "%s error\n", __func__);
            return -EINVAL;
        }
    }
    return 0;
}

int emmc_otp_get_status(struct otp* otp_device, unsigned long long start_block,
                        unsigned long long group_count, unsigned int* status, unsigned int* type) {
    unsigned int wp_status = 0;
    unsigned int wp_type[2] = {0, 0};
    int ret = 0;

    if (!otp_device || !status || !type) {
        OTP_LOG("NULL parameter!\n");
        return -EINVAL;
    }

    if (group_count > 32) {
        OTP_LOG(TAG "%s group_count must < 32\n", __func__);
        return -EINVAL;
    }
    ret = emmc_get_write_protect_status((unsigned int)start_block, &wp_status);
    if (!ret) {
        OTP_LOG(TAG "Address 0x%llx WP status is 0x%x\n", start_block, wp_status);
    } else {
        return -EINVAL;
    }
    ret = emmc_get_write_protect_type((unsigned int)start_block, wp_type);
    if (!ret) {
        OTP_LOG(TAG "Address 0x%llx WP type is 0x%.8x %.8x\n", start_block, wp_type[0], wp_type[1]);
    } else {
        return -EINVAL;
    }

    *status = wp_status;
    *type = wp_type[0];
    if (*type == WP_TEMPORARY) *type = WP_PERMANENT;
    return 0;
}

int emmc_storage_init(struct otp* otp_device) {
    FILE* fp = NULL;
    unsigned long long otp_start = 0;
    unsigned long long otp_size = 0;
    unsigned long long wp_grp_size = 0;
    char buffer[256] = {0};
    char* otp_start_path = NULL;
    char* otp_size_path = NULL;
    char otp_block_name[129] = {0};
    char* path_buffer = NULL;
    size_t path_alloc_len = 0;
    ssize_t link_len;
    int n, ret = 0;

    otp_device->block_read = emmc_block_read;
    otp_device->block_write = emmc_block_write;
    otp_device->lock = emmc_otp_lock;
    otp_device->unlock = emmc_otp_unlock;
    otp_device->get_status = emmc_otp_get_status;
    otp_device->read = NULL;
    otp_device->write = NULL;

    link_len = readlink(OTP_BLOCK_PATH, otp_device->otp_blk_path, PATH_MAX - 1);
    if (link_len < 0) {
        OTP_LOG(TAG "%s does not exist\n", OTP_BLOCK_PATH);
        ret = -ENOENT;
        goto out;
    }
    otp_device->otp_blk_path[link_len] = '\0';

    wp_grp_size = get_wp_grp_size(WP_GRP_SIZE_PATH);
    if (!wp_grp_size) {
        OTP_LOG(TAG "get_wp_grp_size failed\n");
        ret = -EINVAL;
        goto out;
    }

    path_buffer = (char*)calloc(1, PATH_MAX);
    if (!path_buffer) {
        OTP_LOG(TAG "fail to alloc path_buffer, size = %d\n", PATH_MAX);
        ret = -EINVAL;
        goto out;
    }

    if (sscanf(otp_device->otp_blk_path, "/dev/block/%128s", otp_block_name) != 1) {
        OTP_LOG(TAG "fail to retrieve partition id\n");
        ret = -EINVAL;
        goto out;
    }

    n = snprintf(path_buffer, PATH_MAX, "/sys/block/mmcblk0/%s", otp_block_name);
    if (n < 0 || n >= PATH_MAX) {
        OTP_LOG(TAG "fail to finish sysfs path for otp partition\n");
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

    OTP_LOG(TAG "Device info: block device path: %s. sysfs start path: %s, %d\n",
            otp_device->otp_blk_path, otp_start_path, PATH_MAX);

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

    otp_device->wp_grp_size = wp_grp_size;
    otp_device->otp_start = 0;
    otp_device->otp_size = otp_size;
    otp_device->partition_start = 0;

    if (otp_start % wp_grp_size) {
        otp_device->otp_start = (wp_grp_size - otp_start % wp_grp_size);
        if (otp_device->otp_start > (otp_start + otp_size)) {
            OTP_LOG(TAG "Invalid otp partition, otp_start: 0x%llx, size: 0x%llx\n", otp_start,
                    otp_size);
            ret = -EINVAL;
            goto out;
        }
    }

    otp_device->blk_sz = EMMC_BLOCK_SIZE;
    otp_device->wp_grp_size *= otp_device->blk_sz;
    otp_device->otp_start *= otp_device->blk_sz;
    otp_device->otp_size *= otp_device->blk_sz;

    OTP_LOG(TAG "wp_grp_size = 0x%llx, otp_start = 0x%llx, otp_size = 0x%llx\n",
            otp_device->wp_grp_size, otp_device->otp_start, otp_device->otp_size);

    ret = 0;

out:
    if (fp) fclose(fp);
    if (path_buffer) free(path_buffer);
    if (otp_start_path) free(otp_start_path);
    if (otp_size_path) free(otp_size_path);
    return ret;
}
