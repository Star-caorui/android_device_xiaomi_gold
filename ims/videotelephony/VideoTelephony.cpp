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

#include "VideoTelephony.h"

#include <cutils/properties.h>
#include <cutils/sockets.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <new>

namespace aidl {
namespace vendor {
namespace mediatek {
namespace hardware {
namespace videotelephony {

namespace {

pthread_t g_vt_vts_thd = 0;
pthread_t g_vt_imcb_thd = 0;
int g_vt_imcb_fd = 0;

void VT_Bind(int* fd, const char* des) {
    if (fd[0] != 0) {
        close(fd[0]);
    }

    VT_AIDL_LOGE("[IVT] [VT THREAD] [VT_Bind] des = %s", des);

    fd[0] = socket_local_client(des, ANDROID_SOCKET_NAMESPACE_RESERVED, SOCK_STREAM);

    VT_AIDL_LOGE("[IVT] [VT THREAD] [VT_Bind] des = %s fd = %d", des, fd[0]);

    int retry = 0;
    while (fd[0] < 0) {
        retry++;

        if (!strcmp(des, "volte_imsvt1") && !VideoTelephony::isIMCBrun()) {
            usleep(3000 * 1000);
        } else {
            usleep(500 * 1000);
        }

        VT_AIDL_LOGE("[IVT] [VT THREAD] [VT_Bind] des = %s Fail to connect . retry count: %d",
                     des, retry);
        fd[0] = socket_local_client(des, ANDROID_SOCKET_NAMESPACE_RESERVED, SOCK_STREAM);
    }

    VT_AIDL_LOGE("[IVT] [VT THREAD] [VT_Bind] des = %s Success fd: %d", des, fd[0]);
    VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_Bind] des = %s initialize communication", des);
}

void* VT_Reader_Thread(void*) {
    VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_READ_Thread] start");

    VideoTelephony* vt = VideoTelephony::getInstance();

    while (true) {
        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_READ_Thread] read from VTS");

        ::android::hardware::EventFlag* efGroup = nullptr;
        std::atomic<uint32_t> mFw(0);
        ::android::status_t status =
                ::android::hardware::EventFlag::createEventFlag(&mFw, &efGroup);
        (void)status;

        int type = 0;
        vt->mWriteFmq->readBlocking(reinterpret_cast<int8_t*>(&type), sizeof(type),
                                    VT_AIDL_FMQ_NOT_FULL, VT_AIDL_FMQ_NOT_EMPTY,
                                    VT_AIDL_READ_WRITE_WAITING_TIME);

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_READ_Thread] type : %d", type);

        int len = 0;
        vt->mWriteFmq->readBlocking(reinterpret_cast<int8_t*>(&len), sizeof(len),
                                    VT_AIDL_FMQ_NOT_FULL, VT_AIDL_FMQ_NOT_EMPTY,
                                    VT_AIDL_READ_WRITE_WAITING_TIME);

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_READ_Thread] len : %d", len);

        unsigned char* outBuffer =
                (len < 0) ? nullptr
                          : static_cast<unsigned char*>(malloc(static_cast<size_t>(len) + 1));
        if (outBuffer == nullptr) {
            VT_AIDL_LOGE("[IVT] [VT THREAD] [VT_READ_Thread] malloc fail, len = %d", len);
            ::android::hardware::EventFlag::deleteEventFlag(&efGroup);
            continue;
        }

        bool ret = vt->mWriteFmq->readBlocking(reinterpret_cast<int8_t*>(outBuffer),
                                               static_cast<size_t>(len), VT_AIDL_FMQ_NOT_FULL,
                                               VT_AIDL_FMQ_NOT_EMPTY,
                                               VT_AIDL_READ_WRITE_WAITING_TIME);
        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_READ_Thread] readblock ret: %d", ret ? 1 : 0);

        ::android::hardware::EventFlag::deleteEventFlag(&efGroup);

        if (vt->getMode() == 1) {
            VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_READ_Thread] write to IMCB");

            if (send(g_vt_imcb_fd, &type, sizeof(type), 0) !=
                static_cast<ssize_t>(sizeof(type))) {
                VT_AIDL_LOGE(
                        "[IVT] [VT THREAD] [VT_READ_Thread] [IMCB] send fail (type) / fd: %d, "
                        "errCode: %d",
                        g_vt_imcb_fd, errno);
                free(outBuffer);
                continue;
            }

            if (send(g_vt_imcb_fd, &len, sizeof(len), 0) !=
                static_cast<ssize_t>(sizeof(len))) {
                VT_AIDL_LOGE(
                        "[IVT] [VT THREAD] [VT_READ_Thread] [IMCB] send fail (len) / fd: %d, "
                        "errCode: %d",
                        g_vt_imcb_fd, errno);
                free(outBuffer);
                continue;
            }

            int lenSent = 0;
            int retLen = static_cast<int>(
                    send(g_vt_imcb_fd, outBuffer, static_cast<size_t>(len), 0));

            while (retLen != (len - lenSent)) {
                if (errno == 0) {
                    VT_AIDL_LOGE(
                            "[IVT] [VT THREAD] [VT_READ_Thread] [IMCB] send remaining (data) / "
                            "fd: %d, retLen: %d, errCode: %d",
                            g_vt_imcb_fd, retLen, errno);
                    lenSent += retLen;
                    retLen = static_cast<int>(
                            send(g_vt_imcb_fd, outBuffer + lenSent,
                                 static_cast<size_t>(len - lenSent), 0));
                } else {
                    VT_AIDL_LOGE(
                            "[IVT] [VT THREAD] [VT_READ_Thread] [IMCB] send fail (data) / fd: %d, "
                            "retLen: %d, errCode: %d",
                            g_vt_imcb_fd, retLen, errno);
                    break;
                }
            }
        }

        free(outBuffer);
    }

    return nullptr;
}

void* VT_IMCB_Thread(void*) {
    VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] start");

    VT_Bind(&g_vt_imcb_fd, "volte_imsvt1");

    VideoTelephony* vt = VideoTelephony::getInstance();

    while (true) {
        int msg_type = 0;
        unsigned int recv_length = 0;
        unsigned char* outBuffer = nullptr;

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] read from IMCB");

        ssize_t ret = recv(g_vt_imcb_fd, &msg_type, sizeof(msg_type), 0);
        if (ret != static_cast<ssize_t>(sizeof(msg_type))) {
            VT_AIDL_LOGE(
                    "[IVT] [VT THREAD] [VT_IMCB_Thread] recv fail (type) / ret = %d / fd: %d / "
                    "err: %s",
                    static_cast<int>(ret), g_vt_imcb_fd, strerror(errno));
            VT_Bind(&g_vt_imcb_fd, "volte_imsvt1");
            continue;
        }

        ret = recv(g_vt_imcb_fd, &recv_length, sizeof(recv_length), 0);
        if (ret != static_cast<ssize_t>(sizeof(recv_length)) ||
            (UINT_MAX - 1) <= recv_length) {
            VT_AIDL_LOGE(
                    "[IVT] [VT THREAD] [VT_IMCB_Thread] recv fail (len) / ret = %d / fd: %d / "
                    "err: %s",
                    static_cast<int>(ret), g_vt_imcb_fd, strerror(errno));
            VT_Bind(&g_vt_imcb_fd, "volte_imsvt1");
            continue;
        }

        outBuffer = static_cast<unsigned char*>(malloc(static_cast<size_t>(recv_length) + 1));
        if (outBuffer == nullptr) {
            VT_AIDL_LOGE("[IVT] [VT THREAD] [VT_IMCB_Thread] malloc fail, recv_length = %u",
                         recv_length);
            VT_Bind(&g_vt_imcb_fd, "volte_imsvt1");
            continue;
        }

        ret = recv(g_vt_imcb_fd, outBuffer, recv_length, 0);
        if (ret != static_cast<ssize_t>(recv_length)) {
            VT_AIDL_LOGE(
                    "[IVT] [VT THREAD] [VT_IMCB_Thread] recv fail (data) / ret = %d / fd: %d / "
                    "err: %s",
                    static_cast<int>(ret), g_vt_imcb_fd, strerror(errno));
            free(outBuffer);
            VT_Bind(&g_vt_imcb_fd, "volte_imsvt1");
            continue;
        }

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] read from IMCB done");

        ::android::hardware::EventFlag* efGroup = nullptr;
        std::atomic<uint32_t> mFw(0);
        ::android::status_t status =
                ::android::hardware::EventFlag::createEventFlag(&mFw, &efGroup);

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] write to VTS (status = %d)", status);
        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] write to VTS (efGroup = %p)",
                     static_cast<void*>(efGroup));

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] write to VTS (type)");
        vt->mReadFmq->writeBlocking(reinterpret_cast<int8_t*>(&msg_type), sizeof(msg_type),
                                    VT_AIDL_FMQ_NOT_FULL, VT_AIDL_FMQ_NOT_EMPTY,
                                    VT_AIDL_READ_WRITE_WAITING_TIME);

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] write to VTS (len)");
        vt->mReadFmq->writeBlocking(reinterpret_cast<int8_t*>(&recv_length), sizeof(recv_length),
                                    VT_AIDL_FMQ_NOT_FULL, VT_AIDL_FMQ_NOT_EMPTY,
                                    VT_AIDL_READ_WRITE_WAITING_TIME);

        VT_AIDL_LOGI("[IVT] [VT THREAD] [VT_IMCB_Thread] write to VTS (buffer)");
        vt->mReadFmq->writeBlocking(reinterpret_cast<int8_t*>(outBuffer), recv_length,
                                    VT_AIDL_FMQ_NOT_FULL, VT_AIDL_FMQ_NOT_EMPTY,
                                    VT_AIDL_READ_WRITE_WAITING_TIME);

        free(outBuffer);
        ::android::hardware::EventFlag::deleteEventFlag(&efGroup);
    }

    return nullptr;
}

}  // namespace

VideoTelephony* VideoTelephony::sVideoTelephony = nullptr;

ndk::ScopedAStatus VideoTelephony::configureFmqMode(int32_t in_mode, int32_t* _aidl_return) {
    VT_AIDL_LOGD("[IVT] configureFmqMode");

    if (VT_AIDL_IS_SET(mInitStatus, VT_AIDL_INIT_STATUS_SET_MODE_DONE)) {
        VT_AIDL_LOGD("[IVT] configureFmqMode, already done, skip");
    } else {
        mMode = in_mode;
        VT_AIDL_SET(mInitStatus, VT_AIDL_INIT_STATUS_SET_MODE_DONE);

        if (mInitStatus == VT_AIDL_INIT_STATUS_ALL_DONE) {
            initialization();
        } else {
            VT_AIDL_LOGI("[IVT] configureFmqMode, getInstance wait client");
        }
    }

    *_aidl_return = 0;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus VideoTelephony::configureFmqSyncRead(
        MQDescriptor<int8_t, SynchronizedReadWrite>* _aidl_return) {
    VT_AIDL_LOGD("[IVT] configureFmqSyncRead");
    ndk::ScopedAStatus status = ndk::ScopedAStatus::ok();

    if (VT_AIDL_IS_SET(mInitStatus, VT_AIDL_INIT_STATUS_SET_READQ_DONE)) {
        VT_AIDL_LOGD("[IVT] configureFmqSyncRead, already done, skip");
        *_aidl_return = mReadFmq->dupeDesc();
        return ndk::ScopedAStatus::ok();
    }

    mReadFmq.reset(new (std::nothrow) vtAiDLFmq(VT_AIDL_MAX_DATA_SIZE, true /* blocking */));

    if (mReadFmq == nullptr || !mReadFmq->isValid()) {
        VT_AIDL_LOGD("[IVT] configureFmqSyncRead fail");
        *_aidl_return = MQDescriptor<int8_t, SynchronizedReadWrite>();
        status = ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    } else {
        VT_AIDL_LOGD("[IVT] configureFmqSyncRead success");

        auto* evFlagWordPtr = mReadFmq->getEventFlagWord();
        if (evFlagWordPtr != nullptr) {
            evFlagWordPtr->store(VT_AIDL_FMQ_NOT_FULL, std::memory_order_relaxed);
            VT_AIDL_LOGD("[IVT] configureFmqSyncRead, evFlagWordPtr init done");
        } else {
            VT_AIDL_LOGD("[IVT] configureFmqSyncRead, evFlagWordPtr = null");
        }

        *_aidl_return = mReadFmq->dupeDesc();
    }

    VT_AIDL_SET(mInitStatus, VT_AIDL_INIT_STATUS_SET_READQ_DONE);

    if (mInitStatus == VT_AIDL_INIT_STATUS_ALL_DONE) {
        initialization();
    } else {
        VT_AIDL_LOGI("[IVT] configureFmqSyncRead, getInstance wait client");
    }

    return status;
}

ndk::ScopedAStatus VideoTelephony::configureFmqSyncWrite(
        MQDescriptor<int8_t, SynchronizedReadWrite>* _aidl_return) {
    VT_AIDL_LOGD("[IVT] configureFmqSyncWrite");
    ndk::ScopedAStatus status = ndk::ScopedAStatus::ok();

    if (VT_AIDL_IS_SET(mInitStatus, VT_AIDL_INIT_STATUS_SET_WRITEQ_DONE)) {
        VT_AIDL_LOGD("[IVT] configureFmqSyncRead, already done, skip");
        *_aidl_return = mWriteFmq->dupeDesc();
        return ndk::ScopedAStatus::ok();
    }

    mWriteFmq.reset(new (std::nothrow) vtAiDLFmq(VT_AIDL_MAX_DATA_SIZE, true /* blocking */));

    if (mWriteFmq == nullptr || !mWriteFmq->isValid()) {
        VT_AIDL_LOGD("[IVT] configureFmqSyncWrite fail");
        *_aidl_return = MQDescriptor<int8_t, SynchronizedReadWrite>();
        status = ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    } else {
        VT_AIDL_LOGD("[IVT] configureFmqSyncWrite success");

        auto* evFlagWordPtr = mWriteFmq->getEventFlagWord();
        if (evFlagWordPtr != nullptr) {
            evFlagWordPtr->store(VT_AIDL_FMQ_NOT_FULL, std::memory_order_relaxed);
            VT_AIDL_LOGD("[IVT] configureFmqSyncWrite, evFlagWordPtr init done");
        } else {
            VT_AIDL_LOGD("[IVT] configureFmqSyncWrite, evFlagWordPtr = null");
        }

        *_aidl_return = mWriteFmq->dupeDesc();
    }

    VT_AIDL_SET(mInitStatus, VT_AIDL_INIT_STATUS_SET_WRITEQ_DONE);

    if (mInitStatus == VT_AIDL_INIT_STATUS_ALL_DONE) {
        initialization();
    } else {
        VT_AIDL_LOGI("[IVT] configureFmqSyncWrite, getInstance wait client");
    }

    return status;
}

int VideoTelephony::getMode() {
    return mMode;
}

int VideoTelephony::isImsVideoCallon() {
    char vilte_prop_val[100] = {0};
    char viwifi_prop_val[100] = {0};

    property_get("persist.vendor.vilte_support", vilte_prop_val, "0");
    property_get("persist.vendor.viwifi_support", viwifi_prop_val, "0");

    if (atoi(vilte_prop_val) == 1 || atoi(viwifi_prop_val) == 1) {
        VT_AIDL_LOGD("[IVT] isImsVideoCallon : True");
        return VT_AIDL_TRUE;
    } else {
        VT_AIDL_LOGD("[IVT] isImsVideoCallon : False");
        return VT_AIDL_FALSE;
    }
}

int VideoTelephony::isIMCBrun() {
    char prop_val[100] = {0};

    property_get("init.svc.vendor.volte_imcb", prop_val, "running");

    if (!strcmp(prop_val, "running")) {
        VT_AIDL_LOGD("[IVT] isIMCBrun : True");
        return VT_AIDL_TRUE;
    } else {
        VT_AIDL_LOGD("[IVT] isIMCBrun : False");
        return VT_AIDL_FALSE;
    }
}

void VideoTelephony::initAIDLInstance(VideoTelephony* instance) {
    sVideoTelephony = instance;
    if (instance != nullptr) {
        instance->mInitStatus = 0;
        instance->mMode = 0;
    } else {
        VT_AIDL_LOGD("[IVT] sVideoTelephony null");
    }
}

VideoTelephony* VideoTelephony::getInstance() {
    VT_AIDL_LOGD("[IVT] getInstance");

    if (sVideoTelephony == nullptr) {
        VT_AIDL_LOGD("[IVT] getInstance : new instance, error!!");
    }

    return sVideoTelephony;
}

int VideoTelephony::initialization() {
    VT_AIDL_LOGD("[IVT] initialization");

    if (VideoTelephony::isImsVideoCallon()) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        int ret = pthread_create(&g_vt_vts_thd, &attr, VT_Reader_Thread, nullptr);
        pthread_attr_destroy(&attr);
        if (ret < 0) {
            VT_AIDL_LOGE("[IVT] [VT THREAD] Fail to create thread");
            return VT_AIDL_FALSE;
        }
    }

    if (VideoTelephony::isImsVideoCallon()) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        int ret = pthread_create(&g_vt_imcb_thd, &attr, VT_IMCB_Thread, nullptr);
        pthread_attr_destroy(&attr);
        if (ret < 0) {
            VT_AIDL_LOGE("[IVT] [VT THREAD] Fail to create imcb thread");
            return VT_AIDL_FALSE;
        }
    }

    return VT_AIDL_TRUE;
}

}  // namespace videotelephony
}  // namespace hardware
}  // namespace mediatek
}  // namespace vendor
}  // namespace aidl
