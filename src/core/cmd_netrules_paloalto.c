/* src/core/cmd_netrules_paloalto.c -- Palo Alto PAN-OS and Panorama.
 *
 * The pattern language is described in cmd_netrules.h. The order of the rows
 * does not matter; they are grouped for reading. */
#include "cmd_netrules.h"

static const NetRule panos_rules[] = {
    /* Read */
    { "show* ...", CMD_READ, 0, NULL },
    { "{less|diff|find|ping|traceroute|nslookup|test|exit|quit|top|up|check|tail} ...",
      CMD_READ, 0, NULL },
    /* output-format preference only, not a config change */
    { "set cli ...",              CMD_READ, 0, NULL },
    { "commit validate ...",      CMD_READ, 0, NULL },
    { "request license info ...", CMD_READ, 0, NULL },
    { "request support info ...", CMD_READ, 0, NULL },
    { "debug show ...",           CMD_READ, 0, NULL },

    /* Read, but what they print holds password hashes and encrypted keys. The
     * last three are configuration mode, where a bare "show" prints the whole
     * tree. */
    { "SHow CONFig {RUNning|CANdidate|MERged|SAVed|pushed-shared-policy|pushed-template}"
      " ...", CMD_UNKNOWN, NR_SENSITIVE, "reads stored secrets" },
    { "SHow SYstem STAte ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow {mgt-config|deviceconfig|shared} ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },
    { "SHow {template|template-stack} ... config ...", CMD_UNKNOWN,
      NR_SENSITIVE, "reads stored secrets" },

    /* The candidate configuration */
    { "{configure|set|edit|rename|copy|move|override|revert|import} ...", CMD_WRITE, 0,
      "config command: {1}" },
    { "save ...",       CMD_WRITE, 0, "save config" },
    { "scp import ...", CMD_WRITE, 0, "scp import" },
    { "scp ...",        CMD_WRITE, 0, NULL },
    { "scp export ...", CMD_WRITE, NR_SENSITIVE, "sends device files to another host" },
    { "set deviceconfig system ... {ip-address|netmask|default-gateway} ...", CMD_CRITICAL, 0,
      "set deviceconfig system {+}: can strand management session" },
    { "commit ...",     CMD_CRITICAL, 0, "commit: applies config changes" },
    { "commit-* ...",   CMD_CRITICAL, 0, "commit-all: pushes config to devices" },
    { "delete ...",     CMD_CRITICAL, 0, "delete: removes config objects" },
    { "rollback ...",   CMD_CRITICAL, 0, "rollback: reverts config" },
    { "load {config|named-configuration} ...", CMD_CRITICAL, 0,
      "load {2}: replaces running config" },

    /* request */
    { "request ...", CMD_WRITE, 0, "request command" },
    { "request {restart|shutdown} ...", CMD_CRITICAL, 0, "request {2}: system action" },
    { "request system private-data-reset* ...", CMD_CRITICAL, 0,
      "request system private-data-reset" },
    { "request system software install ...", CMD_CRITICAL, 0, "request system software install" },
    { "request system software download ...", CMD_WRITE, 0, "request system software download" },
    { "request certificate delete ...", CMD_CRITICAL, 0, "request certificate delete" },
    { "request certificate {generate|import} ...", CMD_WRITE, 0, "request certificate {3}" },
    { "request license deactivate ...", CMD_CRITICAL, 0, "request license deactivate" },
    { "request license {activate|fetch} ...", CMD_WRITE, 0, "request license {3}" },
    { "request {content|anti-virus|wildfire} ... install ...", CMD_CRITICAL, 0,
      "request {2} upgrade install" },
    { "request {high-availability*|ha} {state|sync-to-remote*} ...", CMD_CRITICAL, 0,
      "request {2} state: HA state change" },
    { "request plugins ... install ...", CMD_CRITICAL, 0,
      "request plugins install: restarts services" },
    { "request global-protect-gateway* client-logout ...", CMD_CRITICAL, 0,
      "request global-protect-gateway client-logout" },
    { "request vpn {ipsec-sa|ike-sa} ... clear ...", CMD_CRITICAL, 0,
      "request vpn {3} clear: drops VPN sessions" },

    /* clear */
    { "clear ...", CMD_WRITE, 0, "clear command" },
    { "clear session ...", CMD_WRITE, 0, "clear session" },
    { "clear session all ...", CMD_CRITICAL, 0, "clear session all: drops all sessions" },
    { "clear log ...", CMD_CRITICAL, 0, "clear log: deletes logs" },
    { "clear dos-block-table ...", CMD_CRITICAL, 0, "clear dos-block-table" },
    { "clear {counter|arp|mac|ndp} ...", CMD_WRITE, 0, "clear {2}" },

    /* debug: the rest of the tree is unrecognised */
    { "debug software restart ...", CMD_CRITICAL, 0, "debug software restart" },
    { "debug dataplane reset ...",  CMD_CRITICAL, 0, "debug dataplane reset" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_panos = {
    panos_rules, NULL, "unrecognised PAN-OS command: {1}"
};
