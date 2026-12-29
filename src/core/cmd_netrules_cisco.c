/* src/core/cmd_netrules_cisco.c -- Cisco IOS / IOS-XE, NX-OS and ASA.
 *
 * The pattern language is described in cmd_netrules.h. NX-OS and ASA rate
 * their own verbs here and fall through to the IOS table for the rest. The
 * order of the rows does not matter; they are grouped for reading. */
#include "cmd_netrules.h"

static const NetRule ios_rules[] = {
    /* "do CMD" runs an exec-mode command from configuration mode. NX-OS and
     * ASA reach this row too, and their own rows judge CMD as well. */
    { "do ...", CMD_READ, NR_INNER, NULL },

    /* IOS accepts any unambiguous prefix of a keyword. These rows name the
     * shortest prefix a family of lookalikes cannot share: "conf" (not "con",
     * which is "connect") and "deb". */
    { "CONFigure Terminal ...", CMD_WRITE, 0, "configure terminal: enters config mode" },
    /* debug can saturate the CPU and the console; undebug is the remedy and
     * only changes what is being traced. */
    { "DEBug ...",   CMD_CRITICAL, 0, "debug: can saturate the device CPU and console" },
    { "UNDebug ...", CMD_WRITE,    0, "undebug: changes what is traced" },

    /* Read */
    { "show* ...", CMD_READ, 0, NULL },
    { "{ping|traceroute|terminal|enable|disable|exit|end|dir|verify|more|where|who} ...",
      CMD_READ, 0, NULL },
    /* Read, but what they print holds passwords, keys or hashes */
    { "SHow {RUnning-config|STARtup-config|CONFiguration|TECh-support|HIStory} ...",
      CMD_UNKNOWN, NR_SENSITIVE, "reads stored secrets" },
    { "SHow ARChive CONFig ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow ARChive LOG CONFig ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow CRypto ISakmp KEy ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow CRypto KEYRing ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow KEy CHain ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow SNmp {COMmunity|USer} ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "MOre ... @cfg ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    /* cancels a pending reload */
    { "reload cancel ...", CMD_READ, 0, NULL },

    /* A config change, not the mode change a bare "enable" is. */
    { "enable {secret|password} ...", CMD_WRITE, 0,
      "enable {2}: sets the privileged-mode secret" },

    /* Critical: reboots, restarts, images */
    { "reload ...",   CMD_CRITICAL, 0, "reload: device reboot" },
    { "shutdown ...", CMD_CRITICAL, 0, "shutdown: disables interface" },
    { "redundancy {force-switchover|reload} ...", CMD_CRITICAL, 0, "redundancy {2}" },
    { "hw-module ... {reset|reload} ...", CMD_CRITICAL, 0, "hw-module {+}: hardware restart" },
    { "microcode reload ...",  CMD_CRITICAL, 0, "microcode reload" },
    { "default interface ...", CMD_CRITICAL, 0, "default interface: resets to defaults" },
    { "boot system ...",       CMD_CRITICAL, 0, "boot system: changes next-boot image" },
    { "test crash ...",        CMD_CRITICAL, 0, "test crash: forces a device crash" },
    { "write core ...",        CMD_CRITICAL, 0, "write core: forces a core dump" },
    { "install {add|activate|commit|remove} ...", CMD_CRITICAL, 0,
      "install {2}: IOS-XE image install" },
    { "request platform ... install ...", CMD_CRITICAL, 0,
      "request platform software package install" },
    { "request ...", CMD_WRITE, 0, "request command" },
    /* IOS-XR */
    { "commit replace ...",  CMD_CRITICAL, 0, "commit replace: IOS-XR config replacement" },
    { "process restart ...", CMD_CRITICAL, 0, "process restart: IOS-XR daemon restart" },

    /* Critical: the configuration and the file systems. Only the last word of
     * a copy decides: "copy running-config tftp:" is an export, with
     * "running-config" as its source. */
    { "copy ... {running-config|startup-config}", CMD_CRITICAL, 0,
      "copy to {+}: replaces device config" },
    { "conf* replace ...", CMD_CRITICAL, 0, "config replace" },
    { "write erase ...",   CMD_CRITICAL, 0, "write erase: clears startup config" },
    { "erase {startup*|nvram*} ...", CMD_CRITICAL, 0, "erase config" },
    /* flags may come before the path: "delete /force /recursive flash:x" */
    { "erase ... @fs ...", CMD_CRITICAL, 0, "erase config" },
    { "{delete|format|squeeze} ... @fs ...", CMD_CRITICAL, 0, "{1} device filesystem" },

    /* clear */
    { "clear crypto ...",     CMD_CRITICAL, 0, "clear crypto: drops VPN sessions" },
    { "clear {bgp|isis} ...", CMD_CRITICAL, 0, "clear {2}: resets adjacencies" },
    { "clear ip {bgp*|ospf*|eigrp*|nat*|route*} ...", CMD_CRITICAL, 0,
      "clear ip routing: resets adjacencies" },
    { "clear ...", CMD_WRITE, 0, "clear command" },

    /* no */
    { "no router {ospf|eigrp|bgp} ...", CMD_CRITICAL, 0, "no router: removes routing process" },
    { "no spanning-tree vlan ...",      CMD_CRITICAL, 0, "no spanning-tree vlan" },
    { "no vlan ...",                    CMD_CRITICAL, 0, "no vlan: removes VLAN" },
    { "no ip {routing|access-list*|nat*} ...", CMD_CRITICAL, 0,
      "no ip {3}: traffic drop / lock-out" },
    { "no {interface|username|aaa|line|enable|access-list|crypto|standby|vrrp|hsrp} ...",
      CMD_CRITICAL, 0, "no {2}: traffic drop / lock-out" },
    { "no ...", CMD_WRITE, 0, "no (negation): modifies config" },

    /* Write */
    { "{configure|ip|switchport|channel-group|router|network|route-map|prefix-list|access-list"
      "|username|hostname|banner|logging|copy|boot|archive|license|event|policy-map|class-map"
      "|track|object-group|key|crypto|tunnel|vrf|monitor|mac|errdisable|power|privilege|aaa"
      "|tacacs-server|radius-server|clock|ntp|interface|vlan|spanning-tree|snmp-server|line"
      "|service} ...",
      CMD_WRITE, 0, "config command: {1}" },
    { "write ...", CMD_WRITE, 0, "write memory: saves config" },
    /* only displays the running configuration, but shares write's level */
    { "WRite TERminal ...", CMD_WRITE, NR_SENSITIVE, "shows the running configuration" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_cisco_ios = {
    ios_rules, NULL, "unrecognised IOS command: {1}"
};

static const NetRule nxos_rules[] = {
    /* Read, but what they print holds keys or typed commands */
    { "SHow {TACacs-server|RADius-server} ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow CLi HIStory ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },

    /* Critical */
    { "reload ...",   CMD_CRITICAL, 0, "reload: device/module reboot" },
    /* replaces the running config from a checkpoint */
    { "rollback ...", CMD_CRITICAL, 0, "rollback: replaces running config" },
    { "install {all|activate|deactivate|remove} ...", CMD_CRITICAL, 0,
      "install {2}: system upgrade" },
    { "system switchover ...", CMD_CRITICAL, 0, "system switchover: supervisor failover" },
    { "{out-of-service|poweroff|purge|attach} module ...", CMD_CRITICAL, 0, "{1} module" },
    { "run bash ...",  CMD_CRITICAL, 0, "run bash: drops to a Linux shell" },
    { "boot nxos ...", CMD_CRITICAL, 0, "boot nxos: changes next-boot image" },
    { "guestshell destroy ...", CMD_CRITICAL, 0, "guestshell destroy" },
    { "vpc role preempt ...",   CMD_CRITICAL, 0, "vpc role preempt" },
    { "no vpc ...", CMD_CRITICAL, 0, "no vpc: removes vPC config" },
    /* disabling any feature discards that feature's whole configuration */
    { "no feature * ...",   CMD_CRITICAL, 0, "no feature {3}: discards feature config" },
    { "no vrf context ...", CMD_CRITICAL, 0, "no vrf context: removes VRF" },

    /* Write */
    { "guestshell enable ...", CMD_WRITE, 0, "guestshell enable" },
    { "{feature|checkpoint|vdc} ...", CMD_WRITE, 0, "NX-OS config: {1}" },
    { "switchto vdc ...", CMD_WRITE, 0, "switchto vdc" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_cisco_nxos = { nxos_rules, &netrules_cisco_ios, NULL };

static const NetRule asa_rules[] = {
    /* Read, but it prints pre-shared keys */
    { "SHow CRypto {ISakmp|ikev1|ikev2} KEy ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },

    /* Critical */
    { "no failover ...", CMD_CRITICAL, 0, "no failover: disables HA" },
    { "no nameif ...",   CMD_CRITICAL, 0, "no nameif: removes interface name" },
    { "no context ...",  CMD_CRITICAL, 0, "no context: removes security context" },
    { "no {access-group|nat|object-group|route|tunnel-group} ...", CMD_CRITICAL, 0,
      "no {2}: removes ASA config object" },
    { "failover {active|reload-standby|reset} ...", CMD_CRITICAL, 0, "failover action" },
    { "boot {system|config} ...", CMD_CRITICAL, 0, "boot {2}: changes next-boot image/config" },
    { "upgrade ...", CMD_CRITICAL, 0, "upgrade: image upgrade" },
    { "hw-module module ... reset ...", CMD_CRITICAL, 0, "hw-module module reset" },
    { "crypto key zeroize ...", CMD_CRITICAL, 0, "crypto key zeroize: destroys crypto keys" },
    /* any argument wipes part of the configuration, not just "all" */
    { "clear configure * ...", CMD_CRITICAL, 0, "clear configure {3}: wipes config" },
    { "clear {xlate|conn} ...", CMD_CRITICAL, 0, "clear {2}: drops live NAT/connection state" },
    { "configure factory* ...", CMD_CRITICAL, 0, "configure factory-default" },
    { "vpn-sessiondb logoff ...", CMD_CRITICAL, 0, "vpn-sessiondb logoff: disconnects VPN users" },

    /* Write */
    { "clear {local-host|crashinfo} ...", CMD_WRITE, 0, "clear {2}" },
    { "{nat|access-group|object-group|route|tunnel-group|group-policy|crypto|aaa|policy-map"
      "|service-policy|security-level|nameif|shun|perfmon|capture|dhcpd|webvpn|ssl} ...",
      CMD_WRITE, 0, "ASA config: {1}" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_cisco_asa = { asa_rules, &netrules_cisco_ios, NULL };
