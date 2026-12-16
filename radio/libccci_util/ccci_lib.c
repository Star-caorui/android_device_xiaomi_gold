/*
 * Copyright (C) 2016 The Android Open Source Project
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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "ccci_lib.h"
#include "ccci_lib_platform.h"
#include "hardware/ccci_intf.h"

#define IMG_MAGIC 0x58881688
#define EXT_MAGIC 0x58891689

#define IMG_NAME_SIZE 32
#define IMG_HDR_SIZE 512
#define SEC_IMG_AUTH_SIZE 0x100
#define SEC_IMG_AUTH_ALIGN 0x1000

#define W_BUF_SIZE (1024 * 4)
#define PARTITION_PATH_LEN 128

typedef union {
    struct {
        unsigned int magic;
        unsigned int dsize;
        char name[IMG_NAME_SIZE];
        unsigned int maddr;
        unsigned int mode;
        /* extension */
        unsigned int ext_magic;
        unsigned int hdr_size;
        unsigned int hdr_version;
        unsigned int img_type;
        unsigned int img_list_end;
        unsigned int align_size;
        unsigned int dsize_extend;
        unsigned int maddr_extend;
    } info;
    unsigned char data[IMG_HDR_SIZE];
} prt_img_hdr_t;

static const char* const mdimg_node_normal[3] = {
        "/dev/block/by-name/modem",
        "/dev/block/by-name/md1img",
        "/dev/block/by-name/md3img",
};

static const char* const mdimg_node_coload[3] = {
        "/dev/block/by-name/modem_1",
        "/dev/block/by-name/md1img_1",
        "/dev/block/by-name/md3img",
};

static int is_md_co_load(void) {
    char buf[2] = {0};
    int fd = open("/proc/device-tree/md_co_load/md_co_load", O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    return (n >= 1 && buf[0] == '1' && buf[1] == '\0') ? 1 : 0;
}

/* return 0 if image is found, and return negative value if not */
int find_image_from_pt_internal(int which_md_fd, char* img_name, int* offset, int* img_size) {
    prt_img_hdr_t* p_hdr = NULL;
    int ret, curr_img_size, load_size, sec_padding_size = 0;
    int fd = which_md_fd;

    if (!img_name || !offset || !img_size) return -EINVAL;

    p_hdr = (prt_img_hdr_t*)malloc(sizeof(prt_img_hdr_t));
    if (p_hdr == NULL) {
        LOGE("alloc memory for hdr fail\n");
        ret = -4;
        goto find_exit;
    }
    memset(p_hdr, 0, sizeof(prt_img_hdr_t));
    *offset = 0;

    do {
        load_size = (int)read(fd, (char*)p_hdr, sizeof(prt_img_hdr_t));
        if (load_size != (int)sizeof(prt_img_hdr_t)) {
            LOGE("load hdr fail(%d)\n", load_size);
            ret = -5;
            goto find_exit;
        }
        if (p_hdr->info.magic != IMG_MAGIC) {
            *offset += sec_padding_size;
            lseek(fd, (off_t)(*offset), SEEK_SET);
            load_size = (int)read(fd, (char*)p_hdr, sizeof(prt_img_hdr_t));
            if (load_size != (int)sizeof(prt_img_hdr_t)) {
                LOGE("load hdr fail again(%d)\n", load_size);
                ret = -5;
                goto find_exit;
            }
            if (p_hdr->info.magic != IMG_MAGIC) {
                LOGE("invalid magic(%x) at 0x%x, ref(%x)\n", p_hdr->info.magic, *offset, IMG_MAGIC);
                ret = -6;
                goto find_exit;
            }
        }

        p_hdr->info.name[IMG_NAME_SIZE - 1] = '\0';
        if (strcmp(img_name, p_hdr->info.name) == 0) {
            *offset += (int)sizeof(prt_img_hdr_t);
            *img_size = (int)p_hdr->info.dsize;
            LOGI("find image %s, offset 0x%x, size 0x%x\n", img_name, *offset, *img_size);
            ret = 0;
            break;
        }
        if (p_hdr->info.img_list_end == 0) {
            if (p_hdr->info.align_size != 0) {
                curr_img_size = (int)((p_hdr->info.dsize + p_hdr->info.align_size - 1) &
                                      (~(p_hdr->info.align_size - 1)));
            } else {
                curr_img_size = (int)p_hdr->info.dsize;
                LOGI("image %s align size is 0!\n", img_name);
            }
            if (p_hdr->info.hdr_size != 0) {
                curr_img_size = (int)p_hdr->info.hdr_size + curr_img_size;
            } else {
                curr_img_size = IMG_HDR_SIZE + curr_img_size;
            }
            *offset += curr_img_size;
            sec_padding_size =
                    ((curr_img_size + SEC_IMG_AUTH_ALIGN - 1) & (~(SEC_IMG_AUTH_ALIGN - 1))) -
                    curr_img_size + SEC_IMG_AUTH_SIZE;
            LOGI("next image offset is 0x%x, sec_padding 0x%x\n", *offset, sec_padding_size);

            if (lseek(fd, (off_t)(*offset), SEEK_SET) < 0) {
                LOGE("lseek err! offset 0x%x, errno %d", *offset, errno);
                ret = -1;
                break;
            }
        } else {
            ret = -7;
            break;
        }
    } while (1);

find_exit:
    if (p_hdr) {
        free(p_hdr);
    }
    return ret;
}

/* return which md partition index (0..2) if image is found, negative if not */
int find_image_from_pt(char* img_name, int* offset, int* img_size) {
    int fd = -1, ret = -1, i = 0;
    char partition_path[PARTITION_PATH_LEN];
    char slot_buf[PROPERTY_VALUE_MAX] = {0};
    int coload = is_md_co_load();
    const char* const* nodes = coload ? mdimg_node_coload : mdimg_node_normal;

    AB_image_get(slot_buf);

    for (i = 0; i < 3; i++) {
        int n = snprintf(partition_path, PARTITION_PATH_LEN, "%s%s", nodes[i], slot_buf);
        if (n < 0 || n >= PARTITION_PATH_LEN) {
            return -1;
        }
        fd = open(partition_path, O_RDONLY);
        if (fd < 0) {
            LOGE("open md1img node %s fail! errno = %d\n", partition_path, errno);
            continue;
        }
        ret = find_image_from_pt_internal(fd, img_name, offset, img_size);
        close(fd);
        if (ret != 0) {
            LOGE("not found img:%s in the %s image\n", img_name, partition_path);
        } else {
            ret = i;
            break;
        }
    }
    return ret;
}

static int read_image_from_pt_internal(int which_md_fd, char* img_name, char* buf, int offset,
                                       int read_len) {
    if (lseek(which_md_fd, offset, SEEK_SET) < 0) {
        LOGE("lseek mdimg fail! offset = %d, errno = %d\n", offset, errno);
        return -1;
    }
    int ret = (int)read(which_md_fd, buf, (size_t)read_len);
    if (ret < 0) {
        LOGE("read img %s return %d, errno = %d\n", img_name, ret, errno);
    }
    return ret;
}

/* return restored image size on success, and return negative value if not */
int restore_image_from_pt(char* img_name, char* restore_path) {
    int ret = 0, fd = -1, r_len, rr_len, offset = 0, img_size = 0;
    int w_count, w_len = 0, which_md = -1, which_md_fd = -1;
    char buff[W_BUF_SIZE];
    char partition_path[PARTITION_PATH_LEN];
    char slot_buf[PROPERTY_VALUE_MAX] = {0};

    if (img_name == NULL || restore_path == NULL) {
        LOGE("invalid arg for restore_image_from_pt\n");
        return -1;
    }

    which_md = find_image_from_pt(img_name, &offset, &img_size);
    if (which_md < 0 || which_md >= 3) {
        LOGE("not find %s in partition\n", img_name);
        return -1;
    }
    if ((img_size > 512 * 1024 * 1024) || (img_size < 0)) {
        LOGE("MD image size abnormal %d(>512MB or <0MB)\n", img_size);
        return -1;
    }
    LOGI("img %s (size 0x%x) is at 0x%x in partition\n", img_name, img_size, offset);

    fd = creat(restore_path, 0664);
    if (fd < 0) {
        LOGE("create %s fail, errno %d\n", restore_path, errno);
        return -2;
    }

    AB_image_get(slot_buf);
    const char* const* nodes = is_md_co_load() ? mdimg_node_coload : mdimg_node_normal;
    int n = snprintf(partition_path, PARTITION_PATH_LEN, "%s%s", nodes[which_md], slot_buf);
    if (n < 0 || n >= PARTITION_PATH_LEN) {
        close(fd);
        return -2;
    }

    which_md_fd = open(partition_path, O_RDONLY);
    if (which_md_fd < 0) {
        LOGE("open md1img node %s fail! errno = %d\n", partition_path, errno);
        close(fd);
        return -2;
    }
    LOGI("md %s (md id:%d)\n", partition_path, which_md);

    for (w_count = 0; w_count < img_size;) {
        if (img_size - w_count > W_BUF_SIZE) {
            r_len = W_BUF_SIZE;
        } else {
            r_len = img_size - w_count;
        }
        rr_len = read_image_from_pt_internal(which_md_fd, img_name, buff, offset + w_count, r_len);
        if (rr_len > 0) {
            w_len = (int)write(fd, buff, (size_t)rr_len);
            if (w_len > 0) {
                w_count += w_len;
                ret = w_count;
            } else {
                ret = w_len;
                LOGE("write image %s to %s ret %d, errno %d\n", img_name, restore_path, ret, errno);
                break;
            }
        } else if (rr_len == 0) {
            LOGW("read image %s done, w_count = %d\n", img_name, w_count);
            break;
        } else {
            ret = rr_len;
            LOGE("read image %s ret %d, errno %d\n", img_name, ret, errno);
            break;
        }
    }
    LOGI("restore %s to %s done, return %d\n", img_name, restore_path, ret);

    close(fd);
    close(which_md_fd);
    return ret;
}

static int parse_info(char raw_data[], int raw_size, char name[], char val[], int size) {
    int i, j = 0;
    char tmp_name[32];
    char tmp_val[32];
    int state = 0;

    LOGD("parse_info name:%s", name);

    for (i = 0; i < raw_size; i++) {
        switch (state) {
            case 0:  // Init
                if (raw_data[i] == '[') {
                    j = 0;
                    state = 1;
                }
                break;

            case 1:  // Read name
                if (raw_data[i] == ']') {
                    state = 2;
                    tmp_name[j] = '\0';
                    j = 0;
                } else if ((raw_data[i] == '\r') || (raw_data[i] == '\n')) {
                    j = 0;
                    state = 0;
                } else {
                    if (j >= (int)sizeof(tmp_name) - 1) {
                        LOGE("parse_info tmp_name overflow\n");
                        return -1;
                    }
                    tmp_name[j++] = raw_data[i];
                }
                break;

            case 2:  // Get ':'
                if (raw_data[i] == ':') {
                    state = 3;
                    tmp_val[0] = '\0';
                } else {
                    state = 0;
                }
                break;

            case 3:  // Read value
                if ((raw_data[i] == '\r') || (raw_data[i] == '\n')) {
                    state = 4;
                    tmp_val[j] = '\0';
                    j = 0;
                } else {
                    if (j >= (int)sizeof(tmp_val) - 1) {
                        LOGE("parse_info tmp_val overflow\n");
                        return -1;
                    }
                    tmp_val[j++] = raw_data[i];
                    break;
                }
                __attribute__((fallthrough));

            case 4:  // Check if name matches
                if (strcmp(tmp_name, name) == 0) {
                    snprintf(val, (size_t)size, "%s", tmp_val);
                    return 0;
                }
                state = 0;
                break;

            default:
                break;
        }
    }
    return -1;
}

int query_kcfg_setting(char name[], char val[], int size) {
    char* raw_buf;
    int fd;
    int ret;

    if (!name || !val || size <= 0) return -1;

    fd = open("/sys/kernel/ccci/kcfg_setting", O_RDONLY);
    if (fd < 0) {
        LOGE("open sys file fail(%d)", errno);
        return -1;
    }
    raw_buf = (char*)malloc(4096);
    if (NULL == raw_buf) {
        LOGE("alloc memory fail");
        close(fd);
        return -2;
    }
    ret = (int)read(fd, raw_buf, 4096 - 1);
    if (ret <= 0) {
        LOGE("read info fail ret%d(%d)", ret, errno);
        ret = -3;
        goto _Exit;
    }
    raw_buf[ret] = '\0';
    LOGD("read info:%s", raw_buf);

    ret = parse_info(raw_buf, ret, name, val, size);

_Exit:
    free(raw_buf);
    close(fd);
    return ret;
}

int query_prj_cfg_setting(char name[] __attribute__((unused)),
                          char val[] __attribute__((unused)),
                          int size __attribute__((unused))) {
    return -1;
}

unsigned int ccb_info_len;
static struct ccci_ccb_config* ccci_ccb_ports;
static struct ccci_ccb_control_user* user;
static unsigned char is_cancel_poll;

static int ccci_ccb_ctrl_get(struct ccb_ctrl_info* ctrl_info, unsigned char** address) {
    char dev_port[32];
    unsigned int i;
    int fd = -1, ret, retry;
    int wait_ms = 0;

    snprintf(dev_port, sizeof(dev_port), "%s", "/dev/ccci_ccb_ctrl");
    LOGI("%s: opening %s\n", __func__, dev_port);
    for (retry = 0; retry < 800; retry++) {
        fd = open(dev_port, O_RDWR);
        if (fd >= 0) break;
        if (retry == 0 || retry == 50 || retry == 400) {
            LOGE("open %s failed, errno=%d\n", dev_port, errno);
            if (access(dev_port, F_OK) != 0) {
                LOGE("%s not exist\n", dev_port);
            } else {
                LOGE("%s exist\n", dev_port);
                if (access(dev_port, R_OK) != 0) LOGE("%s no read perm\n", dev_port);
                if (access(dev_port, W_OK) != 0) LOGE("%s no write perm\n", dev_port);
            }
        }
        usleep(10000);
        wait_ms += 10;
    }
    if (fd < 0) {
        LOGE("open %s failed after retries, errno=%d, user%d", dev_port, errno,
             ctrl_info->user_id);
        return -ENODEV;
    }
    LOGI("open %s ok after %d ms\n", dev_port, wait_ms);

    ret = ioctl(fd, CCCI_IOC_GET_CCB_CONFIG_LENGTH, &ccb_info_len);
    if (ret || ccb_info_len == 0) {
        LOGE("CCCI_IOC_GET_CCB_CONFIG_LENGTH fail on %s, err=%d, len=%u\n", dev_port, errno,
             ccb_info_len);
        close(fd);
        return ret ? ret : -EINVAL;
    }
    LOGD("ccb_info_len=%u\n", ccb_info_len);

    if (ccci_ccb_ports == NULL) {
        ccci_ccb_ports =
                (struct ccci_ccb_config*)malloc(sizeof(struct ccci_ccb_config) * ccb_info_len);
        if (ccci_ccb_ports == NULL) {
            LOGD("%s: alloc ccci_ccb_ports failed\n", __func__);
            close(fd);
            return -EFAULT;
        }
    }

    for (i = 0; i < ccb_info_len; i++) {
        ccci_ccb_ports[i].user_id = i;
        ioctl(fd, CCCI_IOC_GET_CCB_CONFIG, &ccci_ccb_ports[i]);
    }

    ret = ioctl(fd, CCCI_IOC_CCB_CTRL_INFO, ctrl_info);
    if (ret) {
        LOGE("CCCI_IOC_CCB_CTRL_INFO fail on %s, err=%d\n", dev_port, errno);
        close(fd);
        return ret;
    }

    LOGD("new ccb_ctrl mmap on %s(%d) for addr=0x%x, len=%u\n", dev_port, fd, ctrl_info->ctrl_addr,
         ctrl_info->ctrl_length);
    *address = (unsigned char*)mmap(NULL, ctrl_info->ctrl_length, PROT_READ | PROT_WRITE,
                                    MAP_SHARED, fd, 0);
    if (*address == MAP_FAILED) {
        if (ctrl_info->ctrl_length > 0) {
            LOGE("mmap on %s failed, %d\n", dev_port, errno);
        }
        close(fd);
        return -EFAULT;
    }

    return fd;
}

/************ for users who control shared memory by themselves **********/
int ccci_smem_get(CCCI_MD md_id, CCCI_USER user_id, unsigned char** address, unsigned int* length) {
    char dev_port[32];
    int fd, ret;
    unsigned int addr = 0, len = 0;
    const char* node_name = ccci_get_node_name(user_id, md_id);

    if (!node_name || !address || !length) {
        LOGE("invalid node/arg for user%d, md%d\n", user_id, md_id);
        return -ENODEV;
    }

    snprintf(dev_port, sizeof(dev_port), "%s", node_name);
    fd = open(dev_port, O_RDWR);
    if (fd < 0) {
        LOGE("open %s failed, errno=%d, user%d, md%d", dev_port, errno, user_id, md_id);
        return -ENODEV;
    }

    ret = ioctl(fd, CCCI_IOC_SMEM_BASE, &addr);
    if (ret) {
        LOGE("CCCI_IOC_SMEM_BASE fail on %s, err=%d\n", dev_port, errno);
        close(fd);
        return ret;
    }

    ret = ioctl(fd, CCCI_IOC_SMEM_LEN, &len);
    if (ret) {
        LOGE("CCCI_IOC_SMEM_LEN fail on %s, err=%d\n", dev_port, errno);
        close(fd);
        return ret;
    }
    LOGD("mmap on %s(%d) for addr=0x%x, len=%u\n", dev_port, fd, addr, len);
    *address = (unsigned char*)mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    *length = len;
    if (*address == MAP_FAILED) {
        LOGE("mmap on %s failed, %d\n", dev_port, errno);
        close(fd);
        return -EFAULT;
    }
    return fd;
}

int ccci_ccb_ctrl_put(int fd, unsigned char* address, unsigned int length) {
    if (fd < 0) return -EINVAL;
    close(fd);
    LOGD("munmap on (%d) for addr=%p, len=%u\n", fd, address, length);
    return munmap(address, length);
}

int ccci_smem_put(int fd, unsigned char* address, unsigned int length) {
    if (fd < 0) return -EINVAL;
    close(fd);
    LOGD("munmap on (%d) for addr=%p, len=%u\n", fd, address, length);
    return munmap(address, length);
}

/************ for md_init to check shared memory **********/
int ccci_ccb_get_config(CCCI_MD md_id, CCCI_USER user_id, unsigned int buffer_id,
                        struct ccci_ccb_size* config) {
    unsigned int i, count;

    if (md_id != MD_SYS1 || !config || !ccci_ccb_ports) return -EINVAL;
    count = 0;
    for (i = 0; i < ccb_info_len; i++) {
        if (ccci_ccb_ports[i].user_id != (unsigned int)(user_id - CCB_START_INDEX)) continue;
        if (count++ == buffer_id) {
            config->ccb_page_header_size = 8;
            config->dl_page_size = ccci_ccb_ports[i].dl_page_size;
            config->ul_page_size = ccci_ccb_ports[i].ul_page_size;
            config->dl_buff_size = ccci_ccb_ports[i].dl_buff_size;
            config->ul_buff_size = ccci_ccb_ports[i].ul_buff_size;
            return 0;
        }
    }
    LOGE("get_config failed, md_id=%d, user_id=%d, buffer_id=%u, ccb_info_len=%u, count=%u\n",
         md_id, user_id, buffer_id, ccb_info_len, count);
    return -EFAULT;
}

static int ccci_ccb_init_user(CCCI_MD md_id, CCCI_USER user_id) {
    int ctrl_fd = -1;
    unsigned char *ctrl_base_address = NULL, *ptr;
    unsigned int i;
    int ret = 0;
    struct buffer_header* header_ptr;
    struct ccb_ctrl_info ctrl_info;

    if (md_id != MD_SYS1) return -EINVAL;

    memset(&ctrl_info, 0, sizeof(ctrl_info));
    ctrl_info.user_id = (unsigned int)(user_id - CCB_START_INDEX);

    ctrl_fd = ccci_ccb_ctrl_get(&ctrl_info, &ctrl_base_address);
    if (ctrl_fd < 0) {
        LOGE("ctrl_fd error. fd=%d\n", ctrl_fd);
        ret = -ENODEV;
        goto exit;
    }

    ptr = ctrl_base_address + ctrl_info.ctrl_offset * sizeof(struct buffer_header) * 2;
    for (i = 0; i < ccb_info_len; i++) {
        if (ccci_ccb_ports[i].user_id != (unsigned int)(user_id - CCB_START_INDEX)) continue;
        LOGD("user %d DL, slot %u, address=%p (%u, %u)\n", user_id, i, ptr,
             ccci_ccb_ports[i].dl_page_size, ccci_ccb_ports[i].dl_buff_size);
        header_ptr = (struct buffer_header*)ptr;
        memset(header_ptr, 0, sizeof(struct buffer_header));
        header_ptr->page_size = ccci_ccb_ports[i].dl_page_size;
        header_ptr->data_buffer_size = ccci_ccb_ports[i].dl_buff_size;
        header_ptr->guard_band_e = TAIL_MAGIC_BEFORE;

        ptr += sizeof(struct buffer_header);

        LOGD("user %d UL, slot %u, address=%p (%u, %u)\n", user_id, i, ptr,
             ccci_ccb_ports[i].ul_page_size, ccci_ccb_ports[i].ul_buff_size);
        header_ptr = (struct buffer_header*)ptr;
        memset(header_ptr, 0, sizeof(struct buffer_header));
        header_ptr->page_size = ccci_ccb_ports[i].ul_page_size;
        header_ptr->data_buffer_size = ccci_ccb_ports[i].ul_buff_size;
        header_ptr->guard_band_e = TAIL_MAGIC_BEFORE;

        ptr += sizeof(struct buffer_header);
    }

exit:
    ccci_ccb_ctrl_put(ctrl_fd, ctrl_base_address, ctrl_info.ctrl_length);
    LOGD("init user%d md%d ret=%d", user_id, md_id, ret);
    return ret;
}

int ccci_ccb_init_users(int md_id) {
    ccci_ccb_init_user((CCCI_MD)md_id, USR_SMEM_CCB_DHL);
    ccci_ccb_init_user((CCCI_MD)md_id, USR_SMEM_CCB_MD_MONITOR);
    ccci_ccb_init_user((CCCI_MD)md_id, USR_SMEM_CCB_META);
    return 0;
}

int ccci_ccb_check_users(int md_id __attribute__((unused))) {
    return 0;
}

int ccci_ccb_exit(void) {
    if (ccci_ccb_ports) {
        free(ccci_ccb_ports);
        ccci_ccb_ports = NULL;
    }
    return 0;
}

static struct ccci_ccb_config* ccci_ccb_query_config(unsigned int user_id, unsigned int buffer_id) {
    unsigned int i;
    unsigned int buffer_count = 0;

    if (!ccci_ccb_ports) return NULL;

    for (i = 0; i < ccb_info_len; i++) {
        if (ccci_ccb_ports[i].user_id == user_id - CCB_START_INDEX) {
            if (buffer_count == buffer_id) return &ccci_ccb_ports[i];
            buffer_count++;
        }
    }
    return NULL;
}

/************ for users who use shared memory through CCB API **********/
int ccci_ccb_get_fd(void) {
    if (user != NULL) return user->fd;
    return -1;
}

int ccci_ccb_register(CCCI_MD md_id, CCCI_USER user_id) {
    unsigned int i;
    unsigned char *ptr, *data_buf_ptr;
    unsigned int data = 0xFF;
    struct ccci_ccb_control_buff* buff;

    if (md_id != MD_SYS1) return -EINVAL;

    is_cancel_poll = 0;
    ccci_ccb_unregister();
    if (user) {
        LOGE("user%d md%d already registered\n", user_id, md_id);
        return -EFAULT;
    }
    user = (struct ccci_ccb_control_user*)malloc(sizeof(struct ccci_ccb_control_user));
    if (!user) {
        LOGE("alloc user%d md%d struct fail\n", user_id, md_id);
        return -EFAULT;
    }
    memset(user, 0, sizeof(struct ccci_ccb_control_user));
    user->fd = user->ctrl_fd = -1;
    user->fd = ccci_smem_get(md_id, user_id, &user->base_address, &user->total_length);
    if (user->fd < 0) {
        free(user);
        user = NULL;
        return -ENODEV;
    }

    ioctl(user->fd, CCCI_IOC_SMEM_GET_STATE, &data);
    if (data != CCB_USER_OK) {
        ccci_ccb_unregister();
        LOGE("register user %d state wrong %u\n", user_id, data);
        return -EINVAL;
    }

    user->ctrl_info.user_id = (unsigned int)(user_id - CCB_START_INDEX);
    user->ctrl_fd = ccci_ccb_ctrl_get(&user->ctrl_info, &user->ctrl_base_address);
    if (user->ctrl_fd < 0) {
        ccci_ccb_unregister();
        return -ENODEV;
    }

    LOGD("register user%d md%d: base=%p, len=%u, ctrl_base=%p, ctrl_offset=%u\n", user_id, md_id,
         user->base_address, user->total_length, user->ctrl_base_address,
         user->ctrl_info.ctrl_offset);

    for (i = 0; i < ccb_info_len; i++) {
        if (ccci_ccb_ports[i].user_id != (unsigned int)(user_id - CCB_START_INDEX)) continue;
        user->buffer_num++;
    }
    if (!user->buffer_num) {
        ccci_ccb_unregister();
        LOGE("user %d of MD %d has no smem info\n", user_id, md_id);
        return -EINVAL;
    }
    user->buffers = (struct ccci_ccb_control_buff*)malloc(sizeof(struct ccci_ccb_control_buff) *
                                                          user->buffer_num);
    if (!user->buffers) {
        ccci_ccb_unregister();
        LOGE("alloc user%d md%d buffer struct fail\n", user_id, md_id);
        return -EFAULT;
    }
    memset(user->buffers, 0, sizeof(struct ccci_ccb_control_buff) * user->buffer_num);

    user->user_id = user_id;
    ptr = user->ctrl_base_address + user->ctrl_info.ctrl_offset * sizeof(struct buffer_header) * 2;
    data_buf_ptr = user->base_address;

    for (i = 0; i < user->buffer_num; i++) {
        buff = user->buffers + i;
        buff->ul_header = NULL;
        buff->dl_header = (struct buffer_header*)ptr;
        ccci_ccb_read_flush(i);
        if (buff->dl_header->read_index != 0) {
            LOGD("dl index: read = %u, free = %u, write = %u, alloc = %u\n",
                 buff->dl_header->read_index, buff->dl_header->free_index,
                 buff->dl_header->write_index, buff->dl_header->allocate_index);
        }
        buff->dl_header->free_index = buff->dl_header->read_index;
        if (buff->dl_header->guard_band == 0 || buff->dl_header->page_size == 0) {
            LOGE("register: DL buffer %u pattern wrong\n", i);
            ccci_ccb_unregister();
            return -EFAULT;
        }
        buff->dl_page_num = buff->dl_header->data_buffer_size / buff->dl_header->page_size;
        buff->dl_header->guard_band_e = TAIL_MAGIC_AFTER;

        ptr += sizeof(struct buffer_header);
        buff->dl_pages = (struct page_header*)data_buf_ptr;

        LOGD("register user%d md%d DL%u, pattern=%x, dl_page=%p\n", user_id, md_id, i,
             buff->dl_header->guard_band, buff->dl_pages);

        data_buf_ptr += buff->dl_header->data_buffer_size;

        buff->ul_header = (struct buffer_header*)ptr;
        buff->ul_header->allocate_index = buff->ul_header->write_index;
        if (buff->ul_header->write_index != 0) {
            LOGD("ul index: read = %u, free = %u, write = %u, alloc = %u\n",
                 buff->ul_header->read_index, buff->ul_header->free_index,
                 buff->ul_header->write_index, buff->ul_header->allocate_index);
        }
        if (buff->ul_header->guard_band == 0 || buff->ul_header->page_size == 0) {
            LOGE("register: UL buffer %u pattern wrong\n", i);
            ccci_ccb_unregister();
            return -EFAULT;
        }
        buff->ul_page_num = buff->ul_header->data_buffer_size / buff->ul_header->page_size;
        buff->ul_header->guard_band_e = TAIL_MAGIC_AFTER;

        ptr += sizeof(struct buffer_header);
        buff->ul_pages = (struct page_header*)data_buf_ptr;

        LOGD("register user%d md%d UL%u, pattern=%x, ul_page=%p\n", user_id, md_id, i,
             buff->ul_header->guard_band, buff->ul_pages);

        data_buf_ptr += buff->ul_header->data_buffer_size;
    }

    return (int)user->buffer_num;
}

int ccci_ccb_cancel_poll(unsigned int cancel) {
    if (!user) return -EFAULT;
    if (cancel) {
        LOGD("%s: cancel=%u\n", __func__, cancel);
        is_cancel_poll = 1;
        int ret = ioctl(user->fd, CCCI_IOC_CCB_CTRL_CANCEL_POLL, 0);
        if (ret < 0) {
            LOGE("CCCI_IOC_CCB_CTRL_CANCEL_POLL failed: %d\n", ret);
        }
        return ret;
    }
    LOGD("%s: reset cancel=%u\n", __func__, cancel);
    is_cancel_poll = 0;
    return 0;
}

int ccci_ccb_unregister(void) {
    unsigned int i;
    int ret = 0;
    struct ccci_ccb_control_buff* buff;

    if (!user) return -EFAULT;
    if (user->buffers) {
        for (i = 0; i < user->buffer_num; i++) {
            buff = user->buffers + i;
            if (buff->dl_header && buff->ul_header) {
                buff->dl_header->guard_band_e = TAIL_MAGIC_BEFORE;
                buff->ul_header->guard_band_e = TAIL_MAGIC_BEFORE;
            } else {
                LOGE("unregister: invalid header DL %p, UL %p\n", buff->dl_header, buff->ul_header);
                break;
            }
        }
    }
    if (user->fd >= 0) ret = ccci_smem_put(user->fd, user->base_address, user->total_length);
    if (user->ctrl_fd >= 0) {
        ccci_ccb_ctrl_put(user->ctrl_fd, user->ctrl_base_address, user->ctrl_info.ctrl_length);
    }
    if (user->buffers) {
        free(user->buffers);
        user->buffers = NULL;
    }
    free(user);
    user = NULL;
    if (ccci_ccb_ports) {
        free(ccci_ccb_ports);
        ccci_ccb_ports = NULL;
    }
    return ret;
}

int ccci_ccb_query_status(void) {
    unsigned int i;
    int ret = CCB_USER_OK;
    struct ccci_ccb_control_buff* buff;

    if (!user || !user->buffers) return -EFAULT;
    for (i = 0; i < user->buffer_num; i++) {
        buff = user->buffers + i;
        if (buff->dl_header->guard_band != HEADER_MAGIC_AFTER) {
            LOGD("user%d DL %u not ready, %x\n", user->user_id, i, buff->dl_header->guard_band);
            ret = CCB_USER_ERR;
            break;
        }
        if (buff->ul_header->guard_band != HEADER_MAGIC_AFTER) {
            LOGD("user%d UL %u not ready, %x\n", user->user_id, i, buff->ul_header->guard_band);
            ret = CCB_USER_ERR;
            break;
        }
    }
    return ret == CCB_USER_OK ? 0 : -EAGAIN;
}

static inline struct page_header* ccci_ccb_get_page(struct buffer_header* buff_h,
                                                    struct page_header* pages, unsigned int index) {
    unsigned char* ptr = (unsigned char*)pages;
    ptr += buff_h->page_size * index;
    return (struct page_header*)ptr;
}

unsigned char* ccci_ccb_write_alloc(unsigned int buffer_id) {
    struct ccci_ccb_control_buff* buff;
    struct page_header* page = NULL;
    unsigned int available, total;

    if (!user || !user->buffers) return NULL;
    if (buffer_id >= user->buffer_num) return NULL;
    buff = user->buffers + buffer_id;

    if (buff->ul_header->guard_band != HEADER_MAGIC_AFTER ||
        buff->ul_header->guard_band_e != TAIL_MAGIC_AFTER) {
        LOGE("write_alloc of user%d buffer%u: MD not ready on UL, pattern=0x%0x, pattern_e=0x%x\n",
             user->user_id, buffer_id, buff->ul_header->guard_band, buff->ul_header->guard_band_e);
        return NULL;
    }

    total = buff->ul_page_num;
    if (total == 0) return NULL;

    if (buff->ul_header->allocate_index == buff->ul_header->free_index) {
        available = total - 1;
    } else if (buff->ul_header->allocate_index > buff->ul_header->free_index) {
        available = total - buff->ul_header->allocate_index + buff->ul_header->free_index - 1;
    } else {
        available = buff->ul_header->free_index - buff->ul_header->allocate_index - 1;
    }
    if (available) {
        page = ccci_ccb_get_page(buff->ul_header, buff->ul_pages, buff->ul_header->allocate_index);
        page->page_status = PAGE_STATUS_ALLOC;
        if (buff->ul_header->allocate_index + 1 >= total) {
            buff->ul_header->allocate_index = 0;
        } else {
            buff->ul_header->allocate_index++;
        }
    }
    return page ? page->buffer : NULL;
}

int ccci_ccb_write_done(unsigned int buffer_id, unsigned char* address, unsigned int length) {
    struct ccci_ccb_control_buff* buff;
    struct page_header* page = NULL;
    struct ccci_ccb_config* config;
    int ret;
    unsigned int data, i;

    if (!user || !user->buffers) return -EFAULT;
    if (buffer_id >= user->buffer_num) return -EINVAL;
    buff = user->buffers + buffer_id;

    if (buff->ul_header->guard_band != HEADER_MAGIC_AFTER ||
        buff->ul_header->guard_band_e != TAIL_MAGIC_AFTER) {
        LOGE("write_done of user%d buffer%u: MD not ready on UL, pattern=0x%0x, pattern=0x%x\n",
             user->user_id, buffer_id, buff->ul_header->guard_band, buff->ul_header->guard_band_e);
        return -EINVAL;
    }
    if (length > buff->ul_header->page_size) {
        LOGE("write_done of user%d buffer%u: invalid length=%u\n", user->user_id, buffer_id,
             length);
        return -EINVAL;
    }

    for (i = 0; i < buff->ul_page_num; i++) {
        page = ccci_ccb_get_page(buff->ul_header, buff->ul_pages, i);
        if (page->buffer == address) break;
    }
    if (!page || i == buff->ul_page_num) {
        LOGE("write done of user%d buffer%u: invalid address=%p\n", user->user_id, buffer_id,
             address);
        return -EINVAL;
    }
    if (page->page_status != PAGE_STATUS_ALLOC) {
        LOGE("write done of user%d buffer%u: invalid page%u, address=%p, status=%u\n",
             user->user_id, buffer_id, i, address, page->page_status);
        return -EINVAL;
    }
    page->page_status = PAGE_STATUS_WRITE_DONE;
    page->valid_length = length;

    asm volatile("dmb ish" ::: "memory");

    i = buff->ul_header->write_index;
    while (i != buff->ul_header->allocate_index) {
        page = ccci_ccb_get_page(buff->ul_header, buff->ul_pages, i);
        if (page->page_status == PAGE_STATUS_WRITE_DONE) {
            if (buff->ul_header->write_index + 1 >= buff->ul_page_num) {
                buff->ul_header->write_index = 0;
            } else {
                buff->ul_header->write_index++;
            }
        } else {
            break;
        }
        i++;
        if (i >= buff->ul_page_num) i = 0;
    }

    LOGD("write done of user%d buffer%u: OK, i=%u write=%u, alloc=%u, free=%u, len=%u\n",
         user->user_id, buffer_id, i, buff->ul_header->write_index, buff->ul_header->allocate_index,
         buff->ul_header->free_index, length);

    config = ccci_ccb_query_config((unsigned int)user->user_id, buffer_id);
    if (!config) {
        LOGE("write done of user%d buffer%u: query_config failed\n", user->user_id, buffer_id);
        return -EINVAL;
    }
    data = config->core_id;
    ret = ioctl(user->fd, CCCI_IOC_SMEM_TX_NOTIFY, &data);
    return ret;
}

static inline unsigned int ccci_ccb_read_available(struct ccci_ccb_control_buff* buff) {
    int available = (int)buff->dl_header->write_index - (int)buff->dl_header->read_index;
    if (available < 0) available += (int)buff->dl_page_num;
    return (unsigned int)available;
}

int ccci_ccb_poll(unsigned int bitmask) {
    int ret = 0, available = 0;
    unsigned int i;
    struct ccci_ccb_control_buff* buff;

retry:
    if (!user || !user->buffers) return -EFAULT;
    if (is_cancel_poll) {
        LOGI("%s: poll cancelled\n", __func__);
        return -ENOTBLK;
    }

    for (i = 0; i < user->buffer_num; i++) {
        if (bitmask & (1U << i)) {
            buff = user->buffers + i;
            if (ccci_ccb_read_available(buff)) {
                available |= (int)(1U << i);
            }
        }
    }

    if (!available) {
        ret = ioctl(user->fd, CCCI_IOC_SMEM_RX_POLL, &bitmask);
        if (ret < 0) {
            if (errno == ENODEV) {
                LOGE("ccb poll fail, ret=%d, md is not ready\n", ret);
                return -2;
            }
            return ret;
        }
        goto retry;
    }

    return available;
}

int ccci_ccb_read_get(unsigned int buffer_id, unsigned char** address, unsigned int* length) {
    struct ccci_ccb_control_buff* buff;
    struct page_header* page;
    unsigned int available;

    if (!user || !user->buffers || !address || !length) return -EFAULT;
    if (buffer_id >= user->buffer_num) return -EINVAL;
    buff = user->buffers + buffer_id;

    if (buff->dl_header->guard_band_e != TAIL_MAGIC_AFTER) {
        LOGE("read get of user%d buffer%u: MD not ready on DL, pattern=0x%0x, pattern_e=0x%x\n",
             user->user_id, buffer_id, buff->dl_header->guard_band, buff->dl_header->guard_band_e);
        return -EINVAL;
    }

    available = ccci_ccb_read_available(buff);
    if (available) {
        page = ccci_ccb_get_page(buff->dl_header, buff->dl_pages, buff->dl_header->read_index);
        if (page->page_status != PAGE_STATUS_WRITE_DONE) {
            LOGE("read get of user%d buffer%u: invalid status=%u, read=%u\n", user->user_id,
                 buffer_id, page->page_status, buff->dl_header->read_index);
            return -EFAULT;
        }
        *address = page->buffer;
        *length = page->valid_length;

        if (buff->dl_header->read_index + 1 >= buff->dl_page_num) {
            buff->dl_header->read_index = 0;
        } else {
            buff->dl_header->read_index++;
        }
    } else {
        *address = NULL;
        *length = 0;
        return -EAGAIN;
    }
    return 0;
}

int ccci_ccb_read_done(unsigned int buffer_id) {
    struct ccci_ccb_control_buff* buff;
    unsigned int free_index_tobe;

    if (!user || !user->buffers) return -EFAULT;
    if (buffer_id >= user->buffer_num) return -EINVAL;
    buff = user->buffers + buffer_id;

    if (buff->dl_header->guard_band_e != TAIL_MAGIC_AFTER) {
        LOGE("read done of user%d buffer%u: MD not ready on DL, pattern=0x%0x, pattern_e=0x%x\n",
             user->user_id, buffer_id, buff->dl_header->guard_band, buff->dl_header->guard_band_e);
        return -EINVAL;
    }

    free_index_tobe = buff->dl_header->free_index + 1;
    if (free_index_tobe >= buff->dl_page_num) free_index_tobe = 0;
    if (buff->dl_header->read_index != free_index_tobe) {
        LOGE("read done of user%d buffer%u: invalid index, read=%u, free=%u\n", user->user_id,
             buffer_id, buff->dl_header->read_index, buff->dl_header->free_index);
        return -EFAULT;
    }

    buff->dl_header->free_index = free_index_tobe;
    return 0;
}

int ccci_ccb_read_flush(unsigned int buffer_id) {
    struct ccci_ccb_control_buff* buff;

    if (!user || !user->buffers) return -EFAULT;
    buff = user->buffers + buffer_id;
    buff->dl_header->read_index = buff->dl_header->write_index;
    buff->dl_header->free_index = buff->dl_header->read_index;
    return 0;
}

int ccci_get_ccb_support(CCCI_USER usr_id, CCCI_MD md_id) {
    struct stat buf;
    char dev_port[32];
    int ret;
    const char* node_name;

    if (md_id != MD_SYS1) return 0;

    node_name = ccci_get_node_name(usr_id, md_id);
    if (!node_name) return 0;

    snprintf(dev_port, sizeof(dev_port), "%s", node_name);

    switch (usr_id) {
        case USR_SMEM_CCB_DHL:
            ret = stat(dev_port, &buf);
            if (ret < 0) {
                LOGE("not support ccb emdlogger\n");
                break;
            }
            return (USR_SMEM_CCB_DHL - CCB_START_INDEX + 1);
        case USR_SMEM_CCB_MD_MONITOR:
            ret = stat(dev_port, &buf);
            if (ret < 0) {
                LOGE("not support ccb md monitor\n");
                break;
            }
            return (USR_SMEM_CCB_MD_MONITOR - CCB_START_INDEX + 1);
        case USR_SMEM_CCB_META:
            ret = stat(dev_port, &buf);
            if (ret < 0) {
                LOGE("not support ccb meta\n");
                break;
            }
            return (USR_SMEM_CCB_META - CCB_START_INDEX + 1);
        default:
            break;
    }
    return 0;
}
