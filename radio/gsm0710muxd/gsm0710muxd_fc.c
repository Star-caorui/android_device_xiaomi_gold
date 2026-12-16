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

#ifdef __MUXD_FLOWCONTROL__

#include <errno.h>
#include <fcntl.h>
#include <paths.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifdef MUX_ANDROID
#include <cutils/properties.h>
#include <cutils/sockets.h>
#endif

#include "gsm0710muxd.h"

#ifndef TCOOFF
#define TCOOFF 0
#define TCOON 1
#define TCIOFF 2
#define TCION 3
#endif

static inline GSM0710_FrameList* _fl_init(GSM0710_FrameList* list);
static inline void _fl_destroy(GSM0710_FrameList* list);
static inline void _fl_cleanNodes(GSM0710_FrameList* list);
static inline int _fl_isEmpty(GSM0710_FrameList* list);
static inline GSM0710_FrameList* _fl_pushFrame(GSM0710_FrameList* list, GSM0710_Frame* frame);
static inline GSM0710_Frame* _fl_popFrame(GSM0710_FrameList* list);

void _fc_chokePty(Channel* channel);
void _fc_releasePty(Channel* channel);
void _fc_initContext(Channel* channel);
void _fc_closeContext(Channel* channel);
void _fc_cacheRemainingFrameData(Channel* channel, GSM0710_Frame* frame, int written);
void _fc_cacheFrameData(Channel* channel, GSM0710_Frame* frame);

extern int watchdog(Serial* serial);
extern int create_thread(pthread_t* thread_id, void* (*thread_function)(void*),
                         void* thread_function_arg);
extern int write_frame(int channel, const unsigned char* input, int length, unsigned char type);
extern void destroy_frame(GSM0710_Frame* frame);

static inline GSM0710_FrameList* _fl_init(GSM0710_FrameList* list) {
    if (list == NULL) {
        GSM0710_FrameList* head = (GSM0710_FrameList*)calloc(1, sizeof(GSM0710_FrameList));
        if (head != NULL) {
            head->next = head;
        } else {
            LOGMUX(LOG_ERR, "malloc failed");
        }
        return head;
    } else {
        if (!(_fl_isEmpty(list))) _fl_cleanNodes(list);
        return list;
    }
}

static inline void _fl_destroy(GSM0710_FrameList* list) {
    if (list != NULL) {
        if (!(_fl_isEmpty(list))) _fl_cleanNodes(list);
        free(list);
    }
}

static inline GSM0710_FrameList* _fl_pushFrame(GSM0710_FrameList* list, GSM0710_Frame* frame) {
    GSM0710_FrameList* head = (GSM0710_FrameList*)calloc(1, sizeof(GSM0710_FrameList));
    if (head != NULL) {
        head->next = list->next;
        head->frame = list->frame;

        list->next = head;
        list->frame = frame;
    } else {
        LOGMUX(LOG_ERR, "malloc failed");
    }
    return head;
}

static inline GSM0710_Frame* _fl_popFrame(GSM0710_FrameList* list) {
    if (_fl_isEmpty(list)) {
        return NULL;
    } else {
        GSM0710_FrameList* node = list->next;
        GSM0710_Frame* frame = node->frame;

        list->next = list->next->next;
        free(node);

        return frame;
    }
}

static inline void _fl_cleanNodes(GSM0710_FrameList* list) {
    GSM0710_Frame* frame;

    while (!_fl_isEmpty(list)) {
        frame = _fl_popFrame(list);
        if (frame != NULL) {
            destroy_frame(frame);
        }
    }
}

static inline int _fl_isEmpty(GSM0710_FrameList* list) {
    if (list == NULL)
        return 1;
    else
        return list->next == list;
}

void _fc_chokePty(Channel* channel) {
    if (channel->id != MUXD_VT_CH_NUM) LOGMUX(LOG_NOTICE, "Chock Pty of Channel:%d", channel->id);
    ioctl(channel->fd, TCXONC, TCIOFF);
}

void _fc_releasePty(Channel* channel) {
    if (channel->id != MUXD_VT_CH_NUM) LOGMUX(LOG_NOTICE, "Release Pty of Channel:%d", channel->id);
    ioctl(channel->fd, TCXONC, TCION);
}

void _fc_initContext(Channel* channel) {
    pthread_mutex_lock(&channel->tx_fc_lock);
    channel->tx_fc_off = 0;
    pthread_mutex_unlock(&channel->tx_fc_lock);

    pthread_mutex_lock(&channel->rx_fc_lock);
    channel->rx_fc_off = 0;
    channel->rx_thread = 0;
    pthread_mutex_unlock(&channel->rx_fc_lock);
    channel->rx_fl = NULL;
    channel->rx_fl_total = 0;
    channel->rx_fl_written = 0;

    pthread_cond_init(&channel->tx_fc_on_signal, NULL);
    pthread_cond_init(&channel->rx_fc_on_signal, NULL);
}

void _fc_closeContext(Channel* channel) {
    pthread_mutex_lock(&channel->tx_fc_lock);
    channel->tx_fc_off = 0;
    pthread_mutex_unlock(&channel->tx_fc_lock);

    pthread_mutex_lock(&channel->rx_fc_lock);
    channel->rx_fc_off = 0;
    channel->rx_thread = 0;
    pthread_mutex_unlock(&channel->rx_fc_lock);

    channel->rx_fl_total = 0;
    channel->rx_fl_written = 0;
    _fl_destroy(channel->rx_fl);
    channel->rx_fl = NULL;
}

void _fc_cacheFrameData(Channel* channel, GSM0710_Frame* frame) {
    LOGMUX(LOG_DEBUG, "Enter");

    if ((channel->rx_fl_total + (unsigned int)frame->length) > RX_FLOW_CTRL_HIGH_WATERMARK) {
        LOGMUX(LOG_DEBUG, "Accumulated_pending_frame_bytes is larger than mark val=%d, drop it",
               RX_FLOW_CTRL_HIGH_WATERMARK);
        serial.in_buf->dropped_count++;
        destroy_frame(frame);
    } else {
        channel->rx_fl_total += (unsigned int)frame->length;
        channel->rx_fl = _fl_pushFrame(channel->rx_fl, frame);
    }

    LOGMUX(LOG_INFO, "Case2:Frame List=%p, pending_frame_bytes=%u, frame_len=%d",
           (void*)channel->rx_fl, channel->rx_fl_total, frame->length);
}

void _fc_cacheRemainingFrameData(Channel* channel, GSM0710_Frame* frame, int written) {
    LOGMUX(LOG_INFO, "Enter");

    if (!_fl_isEmpty(channel->rx_fl)) Gsm0710Muxd_Assert(GSM0710MUXD_FRAMELIST_INIT_ERR);

    channel->rx_fl = _fl_init(channel->rx_fl);
    channel->rx_fl_total = (unsigned int)(frame->length - written);
    channel->rx_fl = _fl_pushFrame(channel->rx_fl, frame);
    channel->rx_fl_written = (unsigned int)written;

    LOGMUX(LOG_INFO, "Case1: FrameList=%p", (void*)channel->rx_fl);
}

static void* retry_write_pty_thread(void* arg) {
    Channel* channel = (Channel*)arg;
    GSM0710_Frame* frame;
    int write_result = 0, written = 0;
    unsigned char msc_cmd[4];
    unsigned int waiting = 0;
    unsigned int msec = 1000;

    LOGMUX(LOG_DEBUG, "Created:Chnl_Num=%d, Frame list ptr = %p", channel->id,
           (void*)channel->rx_fl);

    pthread_mutex_lock(&channel->rx_fc_lock);
    channel->rx_thread = 1;
    frame = _fl_popFrame(channel->rx_fl);
    written = (int)channel->rx_fl_written;
    channel->rx_fl_written = 0;
    pthread_mutex_unlock(&channel->rx_fc_lock);

    if (frame == NULL) {
        Gsm0710Muxd_Assert(GSM0710MUXD_RXTHREAD_ERR);
        return NULL;
    }

    do {
        while (1) {
            LOGMUX(LOG_DEBUG, "written=%d, frame_ptr=%p, frame_len=%d", written, (void*)frame,
                   frame->length);

            if ((write_result = (int)write(channel->fd, frame->data + written,
                                           (size_t)(frame->length - written))) >= 0) {
                LOGMUX(LOG_INFO, "Write %dBytes to PTY Channel:%d", write_result, channel->id);
                written += write_result;
                waiting = 0;

                if (written < frame->length) {
                    usleep(msec * (++waiting));
                } else {
                    written = 0;
                    destroy_frame(frame);
                    break;
                }
            } else {
                switch (errno) {
                    case EINTR:
                        LOGMUX(LOG_NOTICE, "Interrupt signal EINTR caught");
                        break;
                    case EAGAIN:
                        LOGMUX(LOG_NOTICE, "Interrupt signal EAGAIN caught");
                        usleep(msec * ((waiting >= 10) ? waiting : waiting++));
                        break;
                    default:
                        if (channel->reopen) {
                            LOGMUX(LOG_ERR, "channel%d needs to be reopened\n", channel->id);
                            watchdog(&serial);
                        } else {
                            LOGMUX(LOG_ERR,
                                   "Unknown interrupt signal errno=%d caught from write()\n",
                                   errno);
                            Gsm0710Muxd_Assert(GSM0710MUXD_PTY_WRITE_ERR);
                        }
                        break;
                }
            }
        }

        pthread_mutex_lock(&channel->rx_fc_lock);
        frame = _fl_popFrame(channel->rx_fl);
        if (frame == NULL) channel->rx_fc_off = 0;
        pthread_mutex_unlock(&channel->rx_fc_lock);
    } while (frame != NULL);

    memcpy(msc_cmd, msc_channel_cmd, 4);
    msc_cmd[2] = (unsigned char)(msc_cmd[2] | (channel->id << 2));
    write_frame(0, msc_cmd, 4, GSM0710_TYPE_UIH | GSM0710_PF);

    LOGMUX(LOG_DEBUG, "Terminate Retry Write PTY Thread!");

    pthread_mutex_lock(&channel->rx_fc_lock);
    channel->rx_thread = 0;
    pthread_mutex_unlock(&channel->rx_fc_lock);
    pthread_cond_signal(&channel->rx_fc_on_signal);

    return NULL;
}

void start_retry_write_thread(Channel* channel) {
    unsigned char msc_cmd[4];

    LOGMUX(LOG_DEBUG, "Enter");

    memcpy(msc_cmd, msc_channel_cmd, 4);
    msc_cmd[2] = (unsigned char)(msc_cmd[2] | (channel->id << 2));
    msc_cmd[3] = (unsigned char)(msc_cmd[3] | 0x02);
    LOGMUX(LOG_INFO, "Not all requested data are written into serial buffer at this time");

    write_frame(0, msc_cmd, 4, GSM0710_TYPE_UIH | GSM0710_PF);

    LOGMUX(LOG_INFO, "Set FC_OFF_SENDING and rx_fc_off as 1");
    pthread_mutex_lock(&channel->rx_fc_lock);
    if (channel->rx_thread) pthread_cond_wait(&channel->rx_fc_on_signal, &channel->rx_fc_lock);
    channel->rx_fc_off = 1;
    pthread_mutex_unlock(&channel->rx_fc_lock);

    if (create_thread(&channel->push_thread_id, retry_write_pty_thread, (void*)channel) != 0) {
        LOGMUX(LOG_ERR, "Could not create thread retry pty write thread for channel=%d",
               channel->id);
        return;
    }
}

#endif /* __MUXD_FLOWCONTROL__ */
