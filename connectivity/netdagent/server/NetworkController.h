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

#ifndef NETD_SERVER_NETWORK_CONTROLLER_H
#define NETD_SERVER_NETWORK_CONTROLLER_H

#include <list>
#include <map>
#include <set>
#include <stdint.h>
#include <sys/types.h>
#include <vector>

namespace android {
namespace netdagent {

class NetworkController {
  private:
    enum TableType {
        INTERFACE,
        LOCAL_NETWORK,
        LEGACY_NETWORK,
        LEGACY_SYSTEM,
    };

    uint32_t getRouteTableForInterface(const char* interface);
    int modifyIpRoute(uint16_t action, uint32_t table, const char* interface,
                      const char* destination, const char* nexthop);
    int modifyRoute(uint16_t action, const char* interface, const char* destination,
                    const char* nexthop, TableType tableType);

    static const char* const IIF_NONE;
    static const char* const OIF_NONE;
    static const bool ACTION_ADD;
    static const bool ACTION_DEL;

    static const uint32_t ROUTE_TABLE_LOCAL_NETWORK;
    static const uint32_t ROUTE_TABLE_LEGACY_NETWORK;
    static const uint32_t ROUTE_TABLE_LEGACY_SYSTEM;

    static const char* const ROUTE_TABLE_NAME_LOCAL_NETWORK;
    static const char* const ROUTE_TABLE_NAME_LEGACY_NETWORK;
    static const char* const ROUTE_TABLE_NAME_LEGACY_SYSTEM;

    static const char* const ROUTE_TABLE_NAME_LOCAL;
    static const char* const ROUTE_TABLE_NAME_MAIN;

    static const int ROUTE_TABLE_OFFSET_FROM_INDEX;

  public:
    int addRoute(const char* interface, const char* destination, const char* nexthop,
                 TableType tableType);
    int removeRoute(const char* interface, const char* destination, const char* nexthop,
                    TableType tableType);
    int flushRules();
    int flushRoutes(uint32_t table);
    int flushRoutes(const char* interface);
    int forwardIpsec(char* inIface, char* outIface, char* nxthop, char* tableId, int family,
                     int enable);

    static const char* LOCAL_FILTER_FORWARD;
    static const char* LOCAL_MANGLE_PREROUTING;
    static const char* LOCAL_FILTER_INPUT;
    static const char* LOCAL_FILTER_OUT;
};

}  // namespace netdagent
}  // namespace android

#endif  // NETD_SERVER_NETWORK_CONTROLLER_H
