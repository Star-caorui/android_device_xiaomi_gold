/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

const char* msg_format[23] = {NULL};

int format_msg_struct(char* buf, int msg_id, const void* val) {
    (void)msg_id;
    (void)val;
    if (buf != NULL) {
        buf[0] = '\0';
    }
    return 0;
}

int format_msg_str(char* buf, int msg_id, const char* val) {
    (void)msg_id;
    (void)val;
    if (buf != NULL) {
        buf[0] = '\0';
    }
    return 0;
}

int format_msg_int(char* buf, int msg_id, const int* val) {
    (void)msg_id;
    (void)val;
    if (buf != NULL) {
        buf[0] = '\0';
    }
    return 0;
}

int xlog_open(void) {
    return -1;
}

int xlog_close(int fd) {
    (void)fd;
    return 0;
}

int xlog_format_msg(char* buf, int msg_id, const void* val) {
    return format_msg_struct(buf, msg_id, val);
}

int xlog_format_msg_int(char* buf, int msg_id, const int* val) {
    return format_msg_int(buf, msg_id, val);
}

int xlog_send(int msg_id, const void* val) {
    (void)msg_id;
    (void)val;
    return 0;
}

int xlog_send_java(const char* msg) {
    (void)msg;
    return 0;
}

int xlog_send_str(int msg_id, const char* val) {
    (void)msg_id;
    (void)val;
    return 0;
}

int xlog_send_int(int msg_id, const int* val) {
    (void)msg_id;
    (void)val;
    return 0;
}
