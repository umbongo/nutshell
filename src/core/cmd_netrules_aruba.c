/* src/core/cmd_netrules_aruba.c -- Aruba AOS-CX, ArubaOS (controllers and
 * Instant) and AOS-S (HP ProCurve / ProVision).
 *
 * The pattern language is described in cmd_netrules.h. The order of the rows
 * does not matter; they are grouped for reading. */
#include "cmd_netrules.h"

/* ----- AOS-CX ----- */

static const NetRule cx_rules[] = {
    /* Read */
    { "show* ...", CMD_READ, 0, NULL },
    { "{ping|traceroute|enable|disable|exit|end|dir|diff|less|top} ...", CMD_READ, 0, NULL },
    { "checkpoint diff ...", CMD_READ, 0, NULL },
    { "show checkpoint {list|summary|post-configuration} ...", CMD_READ, 0, NULL },

    /* Read, but what they print holds passwords, keys or hashes */
    { "SHow {RUnning-config|STARtup-config|TECh} ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow CHeckpoint * ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow SNmp COMmunity ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },

    /* Critical */
    { "{reload|reboot|start-shell|shutdown} ...", CMD_CRITICAL, 0,
      "{1}: reboot / shell / interface down" },
    /* "boot" itself is the reboot command, not just "boot set-default" */
    { "boot ...",                CMD_CRITICAL, 0, "boot: reboots the switch" },
    { "erase startup* ...",      CMD_CRITICAL, 0, "erase startup-config" },
    { "erase all ...",           CMD_CRITICAL, 0, "erase all" },
    { "checkpoint rollback ...", CMD_CRITICAL, 0, "checkpoint rollback" },
    { "delete flash* ...",       CMD_CRITICAL, 0, "delete flash" },
    { "redundancy switchover ...", CMD_CRITICAL, 0, "redundancy switchover" },
    { "vsx update-software ...", CMD_CRITICAL, 0, "vsx update-software" },
    { "clear ip route all ...",  CMD_CRITICAL, 0, "clear ip route all" },
    /* the last word of a copy is its destination */
    { "copy ... running-config", CMD_CRITICAL, 0, "copy to running-config: replaces live config" },
    { "no {vsx|stacking|spanning-tree|interface|vlan|vrf|user|aaa} ...", CMD_CRITICAL, 0,
      "no {2}: critical config removal" },
    { "no router {bgp|ospf|ospfv3} ...", CMD_CRITICAL, 0,
      "no router {3}: removes routing process" },

    /* Write */
    { "enable {secret|password} ...", CMD_WRITE, 0,
      "enable {2}: sets the privileged-mode secret" },
    { "checkpoint {auto|post-configuration} ...", CMD_WRITE, 0, "checkpoint {2}" },
    { "clear {arp|lldp} ...",    CMD_WRITE, 0, "clear {2}" },
    { "copy ... startup-config", CMD_WRITE, 0, "copy to startup-config: saves config" },
    { "no ...", CMD_WRITE, 0, "no (negation): modifies config" },
    { "{configure|write|interface|vlan|router|ip|user|radius-server|aaa|hostname|ntp|mirror"
      "|banner|ssh|https-server|snmp-server|sflow|lag|lacp|spanning-tree|vrf|dhcp-server} ...",
      CMD_WRITE, 0, "config command: {1}" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_aruba_cx = {
    cx_rules, NULL, "unrecognised AOS-CX command: {1}"
};

/* ----- ArubaOS ----- */

static const NetRule aos_rules[] = {
    /* Read */
    { "show* ...", CMD_READ, 0, NULL },
    { "{ping|traceroute|enable|disable|exit|end} ...", CMD_READ, 0, NULL },
    { "show configuration node-hierarchy ...", CMD_READ, 0, NULL },

    /* Read, but what they print holds passwords, keys or hashes */
    { "SHow {RUnning-config|STARtup-config|CONFiguration|TECh-support} ...",
      CMD_UNKNOWN, NR_SENSITIVE, "reads stored secrets" },
    { "SHow {MGmt-user|local-userdb*} ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },

    /* Critical */
    { "reload ...",        CMD_CRITICAL, 0, "reload: device reboot" },
    { "factory-reset ...", CMD_CRITICAL, 0, "factory-reset: wipes device" },
    { "{halt|disable-ap|convert-aos-ap|shutdown} ...", CMD_CRITICAL, 0,
      "{1}: controller/interface outage" },
    { "crypto-local ... zeroize ...", CMD_CRITICAL, 0,
      "crypto-local zeroize: destroys crypto keys" },
    { "copy ... system:* ...", CMD_CRITICAL, 0, "copy to system: partition image install" },
    { "write erase ...",   CMD_CRITICAL, 0, "write erase: clears config" },
    { "cluster reset ...", CMD_CRITICAL, 0, "cluster reset" },
    { "clear {ap|gap-db} ...", CMD_CRITICAL, 0, "clear {2}" },
    { "clear datapath session ...", CMD_CRITICAL, 0, "clear datapath session" },
    { "delete flash* ...", CMD_CRITICAL, 0, "delete flash" },
    { "whitelist-db del ...", CMD_CRITICAL, 0, "whitelist-db del" },
    { "local-userdb del ...", CMD_CRITICAL, 0, "local-userdb del" },
    { "license del ...",   CMD_CRITICAL, 0, "license del" },
    { "ap wipe ...",       CMD_CRITICAL, 0, "ap wipe: wipes access points" },
    { "apboot ...",        CMD_CRITICAL, 0, "apboot: reboots access points" },
    { "no vrrp ...",       CMD_CRITICAL, 0, "no vrrp: removes HA" },
    { "no user-role ...",  CMD_CRITICAL, 0, "no user-role: removes role" },
    { "no aaa profile ...", CMD_CRITICAL, 0, "no aaa profile: removes AAA profile" },
    { "no wlan ssid-profile ...", CMD_CRITICAL, 0, "no wlan ssid-profile: removes SSID" },

    /* Write */
    { "enable {secret|password} ...", CMD_WRITE, 0,
      "enable {2}: sets the privileged-mode secret" },
    /* every later display prints its secrets unmasked */
    { "encrypt disable ...", CMD_WRITE, NR_SENSITIVE, "shows passwords in clear text" },
    { "local-userdb add ...", CMD_WRITE, 0, "local-userdb add" },
    { "license add ...",      CMD_WRITE, 0, "license add" },
    { "database synchronize ...", CMD_WRITE, 0, "database synchronize" },
    { "no ...", CMD_WRITE, 0, "no (negation): modifies config" },
    { "{configure|write|ap-group|wlan|virtual-ap|ap|interface|ip|vlan|aaa|user-role|hostname"
      "|ntp|snmp-server|backup|restore|ap-rename|ap-regroup|provision-ap|database"
      "|upgrade-profile|master-redundancy|papi-security|firewall|ids|wids} ...",
      CMD_WRITE, 0, "config command: {1}" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_aruba_os = {
    aos_rules, NULL, "unrecognised ArubaOS command: {1}"
};

/* ----- AOS-S (ProCurve) ----- */

static const NetRule procurve_rules[] = {
    /* Read */
    { "show* ...", CMD_READ, 0, NULL },
    { "{ping|traceroute|dir|menu|getmib|walkmib|exit|end|logout|page|terminal} ...",
      CMD_READ, 0, NULL },
    { "show config {files|status} ...", CMD_READ, 0, NULL },

    /* Read, but what they print holds passwords, keys or hashes */
    { "SHow {RUnning-config|STARtup-config|CONFiguration|TECh|SNmp-server} ...",
      CMD_UNKNOWN, NR_SENSITIVE, "reads stored secrets" },

    /* Critical */
    { "{reload|boot|factory-reset} ...", CMD_CRITICAL, 0,
      "{1}: reboot / image change / full wipe" },
    /* ProCurve spells the flash target without a colon ("erase flash"), and
     * every erase form wipes config or flash, so the bare verb is critical. */
    { "erase ...", CMD_CRITICAL, 0, "erase: config or flash wipe" },
    { "delete * ...", CMD_CRITICAL, 0, "delete: file removal on flash" },
    { "copy {tftp|xmodem|usb} ...", CMD_CRITICAL, 0, "copy {2}: imports config/image" },
    { "password clear ...", CMD_CRITICAL, 0, "password clear: removes manager password" },
    { "no {vlan|interface|spanning-tree|router|password|aaa|snmp-server} ...", CMD_CRITICAL, 0,
      "no {2}: traffic drop / lock-out" },
    { "no ip routing ...", CMD_CRITICAL, 0, "no ip routing: traffic drop" },
    { "interface ... disable ...", CMD_CRITICAL, 0, "interface disable: port down" },

    /* Write */
    { "copy ... tftp", CMD_WRITE, 0, "copy to tftp: export" },
    { "copy ...",      CMD_WRITE, 0, "copy command" },
    { "no ...",        CMD_WRITE, 0, "no (negation): modifies config" },
    /* only displays the running configuration, but shares write's level */
    { "WRite TERminal ...", CMD_WRITE, NR_SENSITIVE, "shows the running configuration" },
    { "{configure|write|vlan|interface|trunk|ip|hostname|snmp-server|setmib|aaa|radius-server"
      "|tacacs-server|spanning-tree|password|time|sntp|logging|qos|lldp|stack|kill} ...",
      CMD_WRITE, 0, "config command: {1}" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_hp_procurve = {
    procurve_rules, NULL, "unrecognised ProCurve command: {1}"
};
