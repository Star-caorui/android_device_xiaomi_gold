/*
 * Copyright (C) 2014 MediaTek Inc.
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

#ifndef __NETUTILS_WRAPPER_INTERFACE_H__
#define __NETUTILS_WRAPPER_INTERFACE_H__

#include <pthread.h>
#include <stdint.h>
#include <string>

enum IptablesTarget { V4 = 0, V6 = 1, V4V6 = 2 };
enum IptablesAction { IPTABLES_OFF = 0, IPTABLES_ON = 1, IPTABLES_RESET = 2 };

int execIptables(int target, ...);
int execNdcCmd(const char* command, ...);
uint32_t getRouteTableForInterface(const char* interface);
void removeInterfaceFromTable(const char* interface);

class IptablesInterface {
public:
    IptablesInterface(const char* inIface, const char* outIface, const char* nxthop,
                      const char* tableId, const char* IMSinterfaceIP, const char* epdgTunnel,
                      int family, int refCnt, IptablesAction action);
    virtual ~IptablesInterface();
    int start();
    static void* threadStart(void* handler);

private:
    void run();
    int enableIptables();
    int disableIptables();

    std::string mInIface;
    std::string mOutIface;
    std::string mNxthop;
    std::string mTableId;
    std::string mIMSinterfaceIP;
    std::string mEpdgTunnel;
    int mFamily;
    int mRefCnt;
    int mAction;

    static const char* LOCAL_MANGLE_PREROUTING;
    static const char* LOCAL_FILTER_FORWARD;
    static const char* LOCAL_HAPPY_BOX;
};

#endif /* __NETUTILS_WRAPPER_INTERFACE_H__ */
