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

#ifndef __GSM0710MUXD_H
#define __GSM0710MUXD_H

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define GSM0710_WRITE_RETRIES 5
#define GSM0710_POLLING_INTERVAL 5
#define GSM0710_BUFFER_SIZE 4096

#define MUXD_PTY_READ_ROUND 4
#define MUXD_MALLOC_RETRY 3

#ifndef RX_FLOW_CTRL_M1
#define RX_FLOW_CTRL_M1
#endif
#define RX_FLOW_CTRL_HIGH_WATERMARK 4096

#ifdef MUX_ANDROID
#define MUXD_CH_NUM_CCH 1
#if defined(MTK_MUX_CHANNEL_64)
#define MUXD_CH_NUM_RILD 10
#else
#define MUXD_CH_NUM_RILD 5
#endif
#define MUXD_CH_NUM_PDP 0
#define MUXD_CH_ATCI 1
#define MUXD_CH_NUM_CSD 1

#ifdef __ANDROID_VT_SUPPORT__
#define MUXD_CH_NUM_VT 1
#else
#define MUXD_CH_NUM_VT 0
#endif

#define MUXD_VT_CH_NUM 24
#define MUXD_CSD_CH_NUM 30

#if defined(__CCMNI_SUPPORT__) && defined(__MUX_UT__)
#define MUXD_CH_NUM_TEST 3
#else
#define MUXD_CH_NUM_TEST 0
#endif

#ifdef FUSION_RILD
#define MUXD_CH_NUM_NW 2
#else
#define MUXD_CH_NUM_NW 0
#endif
#endif /* MUX_ANDROID */

#ifdef __MUX_UT__
#define MAX_NON_GEMINI_NON_DATA_CHNL_NUM 5
#define DEFAULT_MUX_UT_LB_TEST_CHNL_NUM 6
#define DEFAULT_MUX_UT_TX_TEST_CHNL_NUM 7
#define DEFAULT_MUX_UT_RX_TEST_CHNL_NUM 8
#endif

#ifndef MUX_ANDROID
#include <syslog.h>
#define LOGMUX(lvl, f, ...)                                                                     \
    do {                                                                                        \
        if (lvl <= syslog_level) {                                                              \
            if (logtofile) {                                                                    \
                fprintf(muxlogfile, "%d:%s(): " f "\n", __LINE__, __FUNCTION__, ##__VA_ARGS__); \
                fflush(muxlogfile);                                                             \
            } else {                                                                            \
                fprintf(stderr, "%d:%s(): " f "\n", __LINE__, __FUNCTION__, ##__VA_ARGS__);     \
            }                                                                                   \
        }                                                                                       \
    } while (0)
#else
#undef LOG_TAG
#define LOG_TAG "RILMUXD"
#include <log/log.h>

#define LOG_EMERG 0
#define LOG_ALERT 1
#define LOG_CRIT 2
#define LOG_ERR 3
#define LOG_WARNING 4
#define LOG_NOTICE 5
#define LOG_INFO 6
#define LOG_DEBUG 7
#define LOG_VERBOSE 8

#define LOGMUX(lvl, f, ...)                                                   \
    do {                                                                      \
        switch (lvl) {                                                        \
            case LOG_WARNING:                                                 \
            case LOG_ERR:                                                     \
                ALOGE("%d:%s(): " f, __LINE__, __FUNCTION__, ##__VA_ARGS__);  \
                break;                                                        \
            case LOG_INFO:                                                    \
                ALOGI("%d:%s(): " f, __LINE__, __FUNCTION__, ##__VA_ARGS__);  \
                break;                                                        \
            case LOG_VERBOSE:                                                 \
                ALOGV("%d:%s(): " f, __LINE__, __FUNCTION__, ##__VA_ARGS__);  \
                break;                                                        \
            default:                                                          \
            case LOG_DEBUG:                                                   \
                ALOGD("%d:%s(): " f, __LINE__, __FUNCTION__, ##__VA_ARGS__);  \
                break;                                                        \
        }                                                                     \
    } while (0)
#endif /* MUX_ANDROID */

#define SYSCHECK(c)                                                                   \
    do {                                                                              \
        if ((c) < 0) {                                                                \
            LOGMUX(LOG_ERR, "system-error: '%s' (code: %d)", strerror(errno), errno); \
            return -1;                                                                \
        }                                                                             \
    } while (0)

#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif

#define gsm0710_buffer_inc(readp, datacount)       \
    do {                                           \
        readp++;                                   \
        datacount--;                               \
        if (readp == buf->endp) readp = buf->data; \
    } while (0)

#define gsm0710_buffer_length(buf) ((buf)->datacount)
#define gsm0710_buffer_free(buf) (GSM0710_BUFFER_SIZE - (buf)->datacount)

#ifndef __PRODUCTION_RELEASE__
#define Gsm0710Muxd_Assert(index)                         \
    do {                                                  \
        LOGMUX(LOG_ERR, "ASSERT : ERROR_CODE=%d", index); \
        abort();                                          \
    } while (0)
#else
extern int g_set_force_assert_flag;
extern int g_set_alarm_flag;
#define Gsm0710Muxd_Assert(index)                         \
    do {                                                  \
        LOGMUX(LOG_ERR, "ASSERT : ERROR_CODE=%d", index); \
        g_set_force_assert_flag = 1;                      \
        set_main_exit_signal(SIGUSR2);                    \
    } while (0)
#endif /* __PRODUCTION_RELEASE__ */

#define BAUDRATE B460800

#define GSM0710_FRAME_FLAG 0xF9
#define GSM0710_FRAME_ADV_FLAG 0x7E
#define GSM0710_FRAME_ADV_ESC 0x7D
#define GSM0710_FRAME_ADV_ESC_COPML 0x20
#define GSM0710_FRAME_ADV_ESCAPED_SYMS                                        \
    {                                                                         \
        GSM0710_FRAME_ADV_FLAG, GSM0710_FRAME_ADV_ESC, 0x11, 0x91, 0x13, 0x93 \
    }
#define GSM0710_PF 0x10
#define GSM0710_CR 0x02
#define GSM0710_EA 0x01

#define GSM0710_TYPE_SABM 0x2F
#define GSM0710_TYPE_UA 0x63
#define GSM0710_TYPE_DM 0x0F
#define GSM0710_TYPE_DISC 0x43
#define GSM0710_TYPE_UIH 0xEF
#define GSM0710_TYPE_UI 0x03

#define GSM0710_CONTROL_PN (0x80 | GSM0710_EA)
#define GSM0710_CONTROL_CLD (0xC0 | GSM0710_EA)
#define GSM0710_CONTROL_PSC (0x40 | GSM0710_EA)
#define GSM0710_CONTROL_TEST (0x20 | GSM0710_EA)
#define GSM0710_CONTROL_MSC (0xE0 | GSM0710_EA)
#define GSM0710_CONTROL_NSC (0x10 | GSM0710_EA)
#define GSM0710_CONTROL_RPN (0x90 | GSM0710_EA)
#define GSM0710_CONTROL_RLS (0x50 | GSM0710_EA)
#define GSM0710_CONTROL_SNC (0xD0 | GSM0710_EA)

#define GSM0710_SIGNAL_FC 0x02
#define GSM0710_SIGNAL_RTC 0x04
#define GSM0710_SIGNAL_RTR 0x08
#define GSM0710_SIGNAL_IC 0x40
#define GSM0710_SIGNAL_DV 0x80
#define GSM0710_SIGNAL_DTR 0x04
#define GSM0710_SIGNAL_DSR 0x04
#define GSM0710_SIGNAL_RTS 0x08
#define GSM0710_SIGNAL_CTS 0x08
#define GSM0710_SIGNAL_DCD 0x80

#define PTY_CHNL_BUF_SIZE 4096
#define ACK_T1_TIMEOUT 2
#define MAX_RESYNC_GET_FRAME_COUNT 3

typedef enum MSC_FC_CMD_STATE { FC_NONE = 0, FC_OFF_SENDING, FC_ON_SENDING } MSC_FC_CMD_STATE;

typedef enum MuxerStates {
    MUX_STATE_OPENING,
    MUX_STATE_INITILIZING,
    MUX_STATE_PARM_NEG,
    MUX_STATE_SABM_CHNL,
    MUX_STATE_MUXING,
    MUX_STATE_CLOSING,
    MUX_STATE_PEER_CLOSING,
    MUX_STATE_OFF,
    MUX_STATES_COUNT
} MuxerStates;

typedef enum SETUP_PTY_CHNL_TYPE {
    SETUP_PTY_CHNL_WO_RESTART = 0,
    SETUP_PTY_CHNL_W_RESTART
} SETUP_PTY_CHNL_TYPE;

typedef enum SHUTDOWN_DEV_TYPE {
    SHUTDOWN_DEV_WO_ACTIVE_FINALIZED = 0,
    SHUTDOWN_DEV_W_ACTIVE_FINALIZED
} SHUTDOWN_DEV_TYPE;

typedef enum GSM0710MUXD_GENERAL_ERR_CODE {
    GSM0710MUXD_SUCCESS = 0,
    GSM0710MUXD_EXCEED_SUPPORTED_VP_NUM,
    GSM0710MUXD_CREATE_THREAD_ERR,
    GSM0710MUXD_PTY_READ_ERR,
    GSM0710MUXD_PTY_WRITE_ERR,
    GSM0710MUXD_GET_CWD_ERR,
    GSM0710MUXD_OPEN_SERIAL_DEV_ERR,
    GSM0710MUXD_EXCEED_SUPPORTED_MAX_CHNL_NUM_ERR,
    GSM0710MUXD_START_MUXER_ERR,
    GSM0710MUXD_UNKNOWN_ERR,
    GSM0710MUXD_CHANNEL_CONFIG_ERR,
    GSM0710MUXD_ALLOC_CHANNEL_ERR,
    GSM0710MUXD_FRAMELIST_INIT_ERR,
    GSM0710MUXD_RXTHREAD_ERR,
    GSM0710MUXD_TXTHREAD_ERR,
    GSM0710MUXD_SERIAL_READ_ERR,
    GSM0710MUXD_SERIAL_WRITE_ERR,
    GSM0710MUXD_SETUP_PTY_ERR,
    GSM0710MUXD_RESTART_PTY_ERR,
    GSM0710MUXD_TXTHREAD_SELECT_ERR,
    GSM0710MUXD_OUT_OF_MEMORY,
    GSM0710MUXD_ERR_CODE_COUNT
} GSM0710MUXD_GENERAL_ERR_CODE;

typedef struct GSM0710_Frame {
    unsigned char channel;
    unsigned char control;
    int length;
    unsigned char* data;
} GSM0710_Frame;

typedef struct GSM0710_FrameList {
    GSM0710_Frame* frame;
    struct GSM0710_FrameList* next;
} GSM0710_FrameList;

typedef struct GSM0710_Buffer {
    unsigned char data[GSM0710_BUFFER_SIZE];
    unsigned char* readp;
    unsigned char* writep;
    unsigned char* endp;
    unsigned int datacount;
    int newdataready;
    int input_sleeping;
    int flag_found;
    unsigned long received_count;
    unsigned long dropped_count;
    unsigned char adv_data[GSM0710_BUFFER_SIZE];
    unsigned int adv_length;
    int adv_found_esc;

    pthread_mutex_t datacount_lock;
    pthread_mutex_t newdataready_lock;
    pthread_mutex_t bufferready_lock;

    pthread_cond_t newdataready_signal;
    pthread_cond_t bufferready_signal;
} GSM0710_Buffer;

typedef struct Gsm0710MuxdFrameEntry {
    unsigned char* frame_data;
    int frame_length;
    struct Gsm0710MuxdFrameEntry* next;
} Gsm0710MuxdFrameEntry;

typedef struct Channel {
    int id;
    int fd;
    char* devicename;
    char* ptsname;
    char* ptslink;

    unsigned char opened : 1, reopen : 1;
    unsigned char sabm_ua_pending : 1, disc_ua_pending : 1;

    int negotiated_N1;
    unsigned char v24_signals;
    pthread_mutex_t reopen_mutex;
#ifdef __MUXD_FLOWCONTROL__
    unsigned char tx_fc_off : 1, rx_fc_off : 1, rx_thread : 1;
    pthread_mutex_t tx_fc_lock;
    pthread_cond_t tx_fc_on_signal;

    pthread_mutex_t rx_fc_lock;
    pthread_cond_t rx_fc_on_signal;

    GSM0710_FrameList* rx_fl;
    unsigned int rx_fl_total;
    unsigned int rx_fl_written;

    pthread_t push_thread_id;
#endif /* __MUXD_FLOWCONTROL__ */
    pthread_t poll_thread_id;
} Channel;

typedef struct Serial {
    char* devicename;
    int fd;
    MuxerStates state;
    GSM0710_Buffer* in_buf;
    GSM0710_Buffer* in_buf_for_bootup;
#ifdef __MUX_UT__
    GSM0710_Buffer* ut_in_buf;
#endif
    unsigned char* adv_frame_buf;
    time_t frame_receive_time;
    int ping_number;
#if (defined(MUX_ANDROID) && !defined(REVERSE_MTK_CHANGE))
    int is_socket;
#endif
} Serial;

typedef struct Poll_Thread_Arg {
    int fd;
    int (*read_function_ptr)(void*);
    void* read_function_arg;
} Poll_Thread_Arg;

typedef struct Channel_Config {
    int pn_dlci;
    int pn_n1;
    char* s_path;
} Channel_Config;

extern Serial serial;
extern Channel channellist[];

extern int syslog_level;
extern int android_log_lvl_convert[];
extern FILE* muxlogfile;

extern unsigned char close_channel_cmd[];
extern unsigned char test_channel_cmd[];
extern unsigned char msc_channel_cmd[];

void set_main_exit_signal(int signal);

#endif /* __GSM0710MUXD_H */
