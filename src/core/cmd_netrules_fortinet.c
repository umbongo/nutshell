/* src/core/cmd_netrules_fortinet.c -- Fortinet FortiOS (FortiGate).
 *
 * The pattern language is described in cmd_netrules.h. The order of the rows
 * does not matter; they are grouped for reading. */
#include "cmd_netrules.h"

static const NetRule fortios_rules[] = {
    /* Read */
    { "{get|end|next|abort|exit} ...", CMD_READ, 0, NULL },

    /* Read, but they print passwords, keys or hashes: every "show" prints
     * configuration, and the tables that hold secrets grow by release */
    { "SHow ...", CMD_SENSITIVE,
      NR_SECRETS, "reads stored secrets" },
    { "get system admin ...", CMD_SENSITIVE,
      NR_SECRETS, "reads stored secrets" },

    /* execute */
    { "execute ...", CMD_WRITE, 0, "execute command" },
    { "execute {ping|traceroute|telnet|ssh|time} ...", CMD_READ, 0, NULL },
    /* alone it shows the time, with one it sets the clock */
    { "execute time * ...", CMD_WRITE, 0, "execute time: sets the clock" },
    { "execute {factoryreset|factoryreset2|erase-disk|formatlogdisk|reboot|shutdown"
      "|disconnect-admin-session} ...",
      CMD_CRITICAL, 0, "execute {2}" },
    { "execute restore ...", CMD_CRITICAL, 0, "execute restore: config/image replacement" },
    { "execute ha ... {failover|synchronize} ...", CMD_CRITICAL, NR_FIRST,
      "execute ha: HA state change" },
    { "execute ha ... manage ...", CMD_WRITE, NR_FIRST, "execute ha manage" },
    { "execute log ... delete-all ...", CMD_CRITICAL, 0,
      "execute log delete-all: log destruction" },
    { "execute router ... clear ...", CMD_CRITICAL, 0,
      "execute router clear: resets routing adjacency" },
    { "execute {update-now|date|cli} ...", CMD_WRITE, 0, "execute {2}" },
    { "execute backup ...", CMD_WRITE, NR_SECRETS, "sends a backup off the device" },
    { "execute tac report ...", CMD_WRITE, NR_SECRETS, "reads stored secrets" },

    /* diagnose */
    { "diagnose ...", CMD_WRITE, 0, "diagnose command" },
    { "diagnose debug ...", CMD_READ, 0, NULL },
    { "diagnose debug {crashlog|config-error-log} ... clear ...", CMD_WRITE, 0,
      "diagnose debug {3} clear: empties a log" },
    { "diagnose debug authd ... clear-logons ...", CMD_WRITE, 0,
      "diagnose debug authd: logs users off" },
    { "diagnose sniffer ... packet ...", CMD_READ, 0, NULL },
    { "diagnose sys ...", CMD_WRITE, 0, "diagnose sys" },
    { "diagnose sys ... top ...", CMD_READ, NR_FIRST, NULL },
    { "diagnose sys ... kill ...", CMD_CRITICAL, NR_FIRST, "diagnose sys kill: process kill" },
    { "diagnose sys ... flash ... format ...", CMD_CRITICAL, NR_FIRST,
      "diagnose sys flash format" },
    { "diagnose hardware ... test ...", CMD_CRITICAL, 0, "diagnose hardware test" },
    { "diagnose vpn ... down ...", CMD_CRITICAL, 0, "diagnose vpn tunnel down: VPN drop" },

    /* Configuration tables */
    { "purge ...",  CMD_CRITICAL, 0, "purge: deletes every entry in the table" },
    { "delete ...", CMD_CRITICAL, 0, "delete: removes a config object" },
    { "{config|edit|set|unset|append|clone|move|rename} ...", CMD_WRITE, 0,
      "config command: {1}" },

    { NULL, 0, 0, NULL }
};

const NetRuleset netrules_fortios = {
    fortios_rules, NULL, "unrecognised FortiOS command: {1}"
};
