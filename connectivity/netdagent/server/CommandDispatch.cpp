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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <unistd.h>
#define LOG_TAG "NetdagentDispatch"
#include "CommandController.h"
#include "CommandDispatch.h"
#include "log/log.h"

using android::netdagent::gCtls;

namespace android {
namespace netdagent {

FirewallCmd::FirewallCmd() : CommandDispatch("firewall") {}

int FirewallCmd::sendGenericOkFail(CommandRespondor* cr, int cond) {
    if (!cond) {
        cr->sendMsg(ResponseCode::CommandOkay, "Firewall command succeeded", false);
    } else {
        cr->sendMsg(ResponseCode::OperationFailed, "Firewall command failed", false);
    }
    return 0;
}

FirewallRule FirewallCmd::parseRule(const char* arg) {
    if (!strcmp(arg, "allow")) {
        return ALLOW;
    } else if (!strcmp(arg, "deny")) {
        return DENY;
    } else {
        ALOGE("failed to parse uid rule (%s)", arg);
        return ALLOW;
    }
}

ChildChain FirewallCmd::parseChildChain(const char* arg) {
    if (!strcmp(arg, "dozable")) {
        return DOZABLE;
    } else if (!strcmp(arg, "standby")) {
        return STANDBY;
    } else if (!strcmp(arg, "powersave")) {
        return POWERSAVE;
    } else if (!strcmp(arg, "none")) {
        return NONE;
    } else {
        ALOGE("failed to parse child firewall chain (%s)", arg);
        return INVALID_CHAIN;
    }
}

FirewallChinaRule FirewallCmd::parseChain(const char* arg) {
    if (!strcmp(arg, "mobile")) {
        return MOBILE;
    } else {
        return WIFI;
    }
}

int FirewallCmd::runCommand(CommandRespondor* cr, int argc, char** argv) {
    if (argc < 2) {
        cr->sendMsg(ResponseCode::CommandSyntaxError, "Missing command", false);
        return 0;
    }

    if (!strcmp(argv[1], "set_udp_forwarding")) {
        if (argc != 5) {
            cr->sendMsg(
                    ResponseCode::CommandSyntaxError,
                    "Usage: firewall set_udp_forwarding internalInterface externalInterface ipAddr",
                    false);
            return 0;
        }
        int res = gCtls->firewallCtrl.setUdpForwarding(argv[2], argv[3], argv[4]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "clear_udp_forwarding")) {
        if (argc != 4) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall clear_udp_forwarding internalInterface externalInterface",
                        false);
            return 0;
        }
        int res = gCtls->firewallCtrl.clearUdpForwarding(argv[2], argv[3]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "get_usb_client")) {
        if (argc != 3) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall get_usb_client interface", false);
            return 0;
        }
        int res = gCtls->firewallCtrl.getUsbClientIp(argv[2]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "set_nsiot_firewall")) {
        int res = gCtls->firewallCtrl.setNsiotFirewall();
        return sendGenericOkFail(cr, res);
    }
    if (!strcmp(argv[1], "clear_nsiot_firewall")) {
        int res = gCtls->firewallCtrl.clearNsiotFirewall();
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "set_volte_nsiot_firewall")) {
        if (argc != 3) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall set_volte_nsiot_firewall <interface>", false);
            return 0;
        }
        int res = gCtls->firewallCtrl.setVolteNsiotFirewall(argv[2]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "clear_volte_nsiot_firewall")) {
        if (argc != 3) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall clearVolteNsiotFirewall <interface>", false);
            return 0;
        }
        int res = gCtls->firewallCtrl.clearVolteNsiotFirewall(argv[2]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "set_plmn_iface_rule")) {
        if (argc != 5) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall set_plmn_iface_rule <channel> <mask> <allow|deny>", false);
            return 0;
        }
        int res = gCtls->firewallCtrl.setPlmnIfaceRule(argv[2], atoi(argv[3]), parseRule(argv[4]));
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "set_interface_for_chain_rule")) {
        if (argc != 5) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall set_interface_for_chain_rule <interface> "
                        "<dozable|powersave> <allow|deny>",
                        false);
            return 0;
        }
        int res = gCtls->firewallCtrl.setInterfaceForChainRule(
                argv[2], parseChildChain(argv[3]), parseRule(argv[4]));
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "priority_set_uid")) {
        if (argc != 3) {
            cr->sendMsg(ResponseCode::CommandSyntaxError, "Usage: firewall priority_set_uid <uid>",
                        false);
            return 0;
        }
        int res = gCtls->firewallCtrl.setpriorityuid(atoi(argv[2]));
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "priority_clear_uid")) {
        if (argc != 3) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall priority_clear_uid <uid>", false);
            return 0;
        }
        int res = gCtls->firewallCtrl.clearpriorityuid(atoi(argv[2]));
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "priority_clear_uid_all")) {
        if (argc != 2) {
            cr->sendMsg(ResponseCode::CommandSyntaxError, "Usage: firewall priority_clear_all",
                        false);
            return 0;
        }
        int res = gCtls->firewallCtrl.clearpriorityuidall();
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "priority_set_toup")) {
        if (argc != 7) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall priority_set_toup <src_ip> <src_port> <dst_ip, "
                        "<dst_port>, <protocol>",
                        false);
            return 0;
        }
        int res = gCtls->firewallCtrl.setprioritytoup(argv[2], argv[3], argv[4], argv[5], argv[6]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "priority_clear_toup")) {
        if (argc != 7) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: firewall priority_clear_toup <src_ip> <src_port> <dst_ip, "
                        "<dst_port>, <protocol>",
                        false);
            return 0;
        }
        int res =
                gCtls->firewallCtrl.clearprioritytoup(argv[2], argv[3], argv[4], argv[5], argv[6]);
        return sendGenericOkFail(cr, res);
    }

    if (!strcmp(argv[1], "priority_clear_toup_all")) {
        if (argc != 2) {
            cr->sendMsg(ResponseCode::CommandSyntaxError, "Usage: firewall priority_clear_toup_all",
                        false);
            return 0;
        }
        int res = gCtls->firewallCtrl.clearprioritytoupall();
        return sendGenericOkFail(cr, res);
    }

    cr->sendMsg(ResponseCode::CommandSyntaxError, "Unknown firewall command", false);
    return 0;
}

int FirewallCmd::runCommand(int argc, char** argv) {
    if (argc < 2) {
        ALOGE("Missing command using %s\n", argv[0]);
        return -1;
    }

    if (!strcmp(argv[1], "set_udp_forwarding")) {
        if (argc != 5) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.setUdpForwarding(argv[2], argv[3], argv[4]);
    }

    if (!strcmp(argv[1], "clear_udp_forwarding")) {
        if (argc != 4) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.clearUdpForwarding(argv[2], argv[3]);
    }

    if (!strcmp(argv[1], "get_usb_client")) {
        if (argc != 3) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.getUsbClientIp(argv[2]);
    }

    if (!strcmp(argv[1], "set_nsiot_firewall")) {
        return gCtls->firewallCtrl.setNsiotFirewall();
    }
    if (!strcmp(argv[1], "clear_nsiot_firewall")) {
        return gCtls->firewallCtrl.clearNsiotFirewall();
    }

    if (!strcmp(argv[1], "set_volte_nsiot_firewall")) {
        if (argc != 3) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.setVolteNsiotFirewall(argv[2]);
    }

    if (!strcmp(argv[1], "clear_volte_nsiot_firewall")) {
        if (argc != 3) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.clearVolteNsiotFirewall(argv[2]);
    }

    if (!strcmp(argv[1], "set_plmn_iface_rule")) {
        if (argc != 5) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.setPlmnIfaceRule(argv[2], atoi(argv[3]), parseRule(argv[4]));
    }

    if (!strcmp(argv[1], "set_uid_fw_rule")) {
        if (argc != 5) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.setUidFwRule(atoi(argv[2]), parseChain(argv[3]),
                                                parseRule(argv[4]));
    }

    if (!strcmp(argv[1], "clear_fw_chain")) {
        if (argc != 3) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.clearFwChain(argv[2]);
    }

    if (!strcmp(argv[1], "set_interface_for_chain_rule")) {
        if (argc != 5) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        return gCtls->firewallCtrl.setInterfaceForChainRule(
                argv[2], parseChildChain(argv[3]), parseRule(argv[4]));
    }

    if (!strcmp(argv[1], "priority_set_uid")) {
        if (argc != 3) {
            ALOGE("Usage: firewall priority_set_uid <uid>");
            return -1;
        }
        return gCtls->firewallCtrl.setpriorityuid(atoi(argv[2]));
    }

    if (!strcmp(argv[1], "priority_clear_uid")) {
        if (argc != 3) {
            ALOGE("Usage: firewall priority_clear_uid <uid>");
            return -1;
        }
        return gCtls->firewallCtrl.clearpriorityuid(atoi(argv[2]));
    }

    if (!strcmp(argv[1], "priority_clear_uid_all")) {
        if (argc != 2) {
            ALOGE("Usage: firewall priority_clear_all");
            return -1;
        }
        return gCtls->firewallCtrl.clearpriorityuidall();
    }

    if (!strcmp(argv[1], "priority_set_toup")) {
        if (argc != 7) {
            ALOGE("Usage: firewall priority_set_toup <src_ip> <src_port> <dst_ip, <dst_port>, "
                  "<protocol>");
            return -1;
        }
        return gCtls->firewallCtrl.setprioritytoup(argv[2], argv[3], argv[4], argv[5], argv[6]);
    }

    if (!strcmp(argv[1], "priority_clear_toup")) {
        if (argc != 7) {
            ALOGE("Usage: firewall priority_clear_toup <src_ip> <src_port> <dst_ip, <dst_port>, "
                  "<protocol>");
            return -1;
        }
        return gCtls->firewallCtrl.clearprioritytoup(argv[2], argv[3], argv[4], argv[5], argv[6]);
    }

    if (!strcmp(argv[1], "priority_clear_toup_all")) {
        if (argc != 2) {
            ALOGE("Usage: firewall priority_clear_toup_all");
            return -1;
        }
        return gCtls->firewallCtrl.clearprioritytoupall();
    }

    ALOGE("Unknown firewall %s command\n", argv[1]);
    return -1;
}

ThrottleCmd::ThrottleCmd() : CommandDispatch("throttle") {}

int ThrottleCmd::runCommand(CommandRespondor* cr, int argc, char** argv) {
    if (argc < 2) {
        cr->sendMsg(ResponseCode::CommandSyntaxError, "Missing argument", false);
        return 0;
    }

    if (!strcmp(argv[1], "cat")) {
        if (argc != 4 || (strcmp(argv[3], "rx") && strcmp(argv[3], "tx"))) {
            cr->sendMsg(ResponseCode::CommandSyntaxError, "Usage: throttle cat <interface> <rx|tx>",
                        false);
            return 0;
        }
        int val = 0;
        int rc = 0;

        if (!strcmp(argv[2], "modem")) {
            if (!strcmp(argv[3], "rx")) {
                rc = gCtls->throttleCtrl.getModemRxThrottle(&val);
            } else {
                rc = gCtls->throttleCtrl.getModemTxThrottle(&val);
            }
        } else {
            if (!strcmp(argv[3], "rx")) {
                rc = gCtls->throttleCtrl.getInterfaceRxThrottle(argv[2], &val);
            } else {
                rc = gCtls->throttleCtrl.getInterfaceTxThrottle(argv[2], &val);
            }
        }

        if (rc) {
            cr->sendMsg(ResponseCode::OperationFailed, "Failed to get throttle", true);
        } else {
            char* msg = NULL;
            if (asprintf(&msg, "%u", val) != -1) {
                cr->sendMsg(ResponseCode::CommandOkay, msg, false);
                free(msg);
            }
        }
        return 0;
    }

    if (!strcmp(argv[1], "set")) {
        if (argc != 5) {
            cr->sendMsg(ResponseCode::CommandSyntaxError,
                        "Usage: throttle set <interface> <rx_kbps> <tx_kbps>", false);
            return 0;
        }
        if (!strcmp(argv[2], "modem")) {
            if (gCtls->throttleCtrl.setModemThrottle(atoi(argv[3]), atoi(argv[4]))) {
                cr->sendMsg(ResponseCode::OperationFailed, "Failed to set modem throttle", true);
            } else {
                cr->sendMsg(ResponseCode::CommandOkay, "Interface throttling set", false);
            }
            return 0;
        }
        if (gCtls->throttleCtrl.setInterfaceThrottle(argv[2], atoi(argv[3]), atoi(argv[4]))) {
            cr->sendMsg(ResponseCode::OperationFailed, "Failed to set throttle", true);
        } else {
            cr->sendMsg(ResponseCode::CommandOkay, "Interface throttling set", false);
        }
        return 0;
    }

    cr->sendMsg(ResponseCode::CommandSyntaxError, "Unknown throttle cmd", false);
    return 0;
}

int ThrottleCmd::runCommand(int argc, char** argv) {
    if (argc < 2) {
        ALOGE("Missing command using %s\n", argv[0]);
        return -1;
    }

    if (!strcmp(argv[1], "cat")) {
        if (argc != 4 || (strcmp(argv[3], "rx") && strcmp(argv[3], "tx"))) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        int val = 0;
        if (!strcmp(argv[2], "modem")) {
            if (!strcmp(argv[3], "rx")) {
                return gCtls->throttleCtrl.getModemRxThrottle(&val);
            }
            return gCtls->throttleCtrl.getModemTxThrottle(&val);
        }
        if (!strcmp(argv[3], "rx")) {
            return gCtls->throttleCtrl.getInterfaceRxThrottle(argv[2], &val);
        }
        return gCtls->throttleCtrl.getInterfaceTxThrottle(argv[2], &val);
    }

    if (!strcmp(argv[1], "set")) {
        if (argc != 5) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        if (!strcmp(argv[2], "modem")) {
            return gCtls->throttleCtrl.setModemThrottle(atoi(argv[3]), atoi(argv[4]));
        }
        return gCtls->throttleCtrl.setInterfaceThrottle(argv[2], atoi(argv[3]), atoi(argv[4]));
    }

    ALOGE("Unknown throttle %s command\n", argv[1]);
    return -1;
}

NetworkCmd::NetworkCmd() : CommandDispatch("network") {}

int NetworkCmd::runCommand(CommandRespondor* cr, int argc, char** argv) {
    if (argc < 2) {
        cr->sendMsg(ResponseCode::CommandSyntaxError, "Missing argument", false);
        return 0;
    }

    //    0       1         2              3           4         5        6        7
    // network forward <enable|disable> <inIface> <outIface> <nxthop> <tableId> <family>
    if (!strcmp(argv[1], "forward")) {
        if (argc < 8) {
            cr->sendMsg(ResponseCode::CommandSyntaxError, "Missing argument", false);
            return 0;
        }
        int family = atoi(argv[7]);
        int enable = !strcmp(argv[2], "enable") ? 1 : 0;
        gCtls->netCtrl.forwardIpsec(argv[3], argv[4], argv[5], argv[6], family, enable);
        cr->sendMsg(ResponseCode::CommandOkay, "network command success", false);
        return 0;
    }

    cr->sendMsg(ResponseCode::CommandSyntaxError, "Unknown network command", false);
    return 0;
}

int NetworkCmd::runCommand(int argc, char** argv) {
    if (argc < 2) {
        ALOGE("Missing command using %s\n", argv[0]);
        return -1;
    }

    //    0       1         2              3           4         5        6        7
    // network forward <enable|disable> <inIface> <outIface> <nxthop> <tableId> <family>
    if (!strcmp(argv[1], "forward")) {
        if (argc < 8) {
            ALOGE("Missing command using %s %s\n", argv[0], argv[1]);
            return -1;
        }
        int family = atoi(argv[7]);
        int enable = !strcmp(argv[2], "enable") ? 1 : 0;
        return gCtls->netCtrl.forwardIpsec(argv[3], argv[4], argv[5], argv[6], family, enable);
    }

    ALOGE("Unknown network %s command\n", argv[1]);
    return -1;
}

}  // namespace netdagent
}  // namespace android
