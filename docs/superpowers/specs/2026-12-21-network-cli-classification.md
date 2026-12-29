# Network CLI command classification: Palo Alto, Cisco, Aruba, Fortinet

**Date**: 2026-12-21
**Status**: The maintainer decided Q1 to Q10 on 2026-12-22: Q1 as Sensitive,
Q2 to Q10 as recommended (section 10), and approved every loosening of
section 9.3 and the data form of appendix A. Approved in full. Built so far:
the data form, and on 2026-12-29 the secret reads (section 4.1, M1 and the
first two bullets of 9.2's P1), with the rulings of section 11, which replace
what this document said about commands that always ask.
**Subject**: `src/core/cmd_classify.c` / `.h`, `src/core/cmd_policy.c`, the
AI panel's Read / Sensitive / Write / Critical strip.
**Covers**: Palo Alto PAN-OS and Panorama; Cisco IOS / IOS-XE, NX-OS and ASA;
Aruba AOS-CX, AOS-S (ProCurve / ProVision) and ArubaOS 8 controllers,
Mobility Conductor and Instant; Fortinet FortiOS (FortiGate) and FortiSwitchOS.

How to read this document: section 1 says what the four levels mean in the
code today. Section 2 says how the classifier sees a network CLI. Section 3
gives the rules used to place every command, and section 4 settles the edge
cases once for all vendors. Sections 5 to 8 are the per-vendor reference,
grouped by OS family and by mode. Section 9 lists every change from today's
behaviour in one place, section 10 the maintainer's decisions on the
questions this raised, and appendix A the data form the rulesets move
to.

In the tables:

- **R**, **S**, **W**, **C** are Read, Sensitive, Write and Critical. Sensitive
  was called Unknown (**U**) until 2026-12-29 (section 11); this document uses
  the new name throughout.
- **W+X** is Write with the secrets bit (`CMD_MASK_SECRETS`): the
  command sends credentials, keys or hashes off the box. Until 2026-12-29 the
  bit made it ask every time; now it is the row's "Exposes secrets" label and
  the level alone decides (section 11).
- A read whose output holds credentials, keys or hashes is **S** (Q1,
  section 4.1), with the reason "reads stored secrets".
- **Today** is what `cmd_classify()` returns on `main` at `48d17cd9`
  (v1.3.32) for that platform, read from the code.
  **Δ** marks a row where the proposal differs from today.
- "Any args" means the level does not depend on what follows the verb.

"All the commands" is taken as every top-level verb of each mode, plus every
subcommand whose level differs from its verb's. Listing every leaf of every
command tree would run to thousands of rows that all inherit their verb's
level; the tables name a subcommand only where it changes the answer. Verb
lists are from current trains (PAN-OS 11.x, IOS-XE 17.x, NX-OS 10.x,
ASA 9.2x, AOS-CX 10.1x, AOS-S 16.1x, ArubaOS 8.1x, FortiOS 7.4/7.6,
FortiSwitchOS 7.4); older trains have fewer verbs, not different meanings.

**A rule in today's code that this document does not name keeps its level.**
The tables are the proposal's changes and the rows needed to explain them;
they are not yet a complete copy of today's rules (appendix A says how they
would become one).

---

## 1. What the levels mean today

From `cmd_classify.h`, `cmd_policy.h` and the strip's tooltips
(`k_cell_tips`, `cmd_policy.c`):

| Level | Code meaning | Tooltip | Gate |
|---|---|---|---|
| Read (0) | "Provably read-only: matched an explicit read rule" | commands that only inspect | Runs at every ceiling |
| Sensitive (1) | "Two kinds of command: those that expose secrets, and those Nutshell cannot identify (unknown commands). Gated like a write" | commands that expose secrets, and commands Nutshell cannot identify, including wrappers that hide what they run | Blocked at a Read ceiling; **runs at a Sensitive ceiling** |
| Write (2) | "Modifies state" | commands that change files or state | Blocked at Read and Sensitive |
| Critical (3) | "Can cause outage/data loss" | commands that can destroy data or the system | Blocked below Critical; the card warns |

The dividing line the 2026-09-11 coverage spec set, and which this document
keeps: **Critical is "a careful engineer would schedule this"**: it drops
traffic, reboots, erases configuration or files, removes an object other
things depend on, or can lock the operator out. **Write is "reversible with
another command"**. **Read changes nothing**. **Sensitive covers two kinds of
command**: those that expose secrets, and those Nutshell cannot identify
(unknown commands), where it is not a level of risk but an absence of
knowledge, the honest answer whenever the classifier cannot see what will run.
Because a Sensitive ceiling runs Sensitive lines, moving a command from Write
to Sensitive is a loosening, and moving it from Sensitive to Write a
tightening.

Two more facts shape the network rows:

- A pipeline or `;`/`&&` chain takes the worst level of its segments, and the
  Auto-approve gate tests the whole set (`cmd_classify_mask()`).
- The secrets bit is not a level. It marks a read of secrets so that it is
  never auto-approved (until section 11). Today the command rules that set it (`printenv`,
  `history`, `kubectl get secret`, ...) run only under the Linux and Unknown
  rulesets; on a device platform only the path and variable scan runs, so no
  device `show` sets it.

## 2. How the classifier sees a network CLI today

- **One line at a time, no mode.** No device ruleset tracks configuration
  mode, the FortiOS `config` table, the PAN-OS hierarchy or the interface a
  line is under. `shutdown` is judged as `shutdown`, whether it follows
  `interface Gi0/1` or `interface Loopback99`. The batch (`cmd_batch.c`)
  classifies each proposed line on its own.
- **Segments.** Device platforms split only on `;` and `&&`. A `|` is a
  display filter, not a pipe: `show run | include ospf` is one segment. The
  device floor (`device_shell_floor()`) then raises a filter that writes
  (`| redirect`, `| tee`, `| append`, `| save`, NX-OS `| email`), a pipe into
  a shell or interpreter, `||` and a lone `&`. A `>` redirect counts only on
  NX-OS.
- **Default.** An unmatched command is **Sensitive** on every device platform
  ("unrecognised IOS command: X" and so on). Wherever a configuration keyword
  `X` is Sensitive, its negation `no X` is usually Write today, through each
  ruleset's catch-all `no` rule.
- **Abbreviations.** Only `conf t` and `debug`/`undebug` (IOS family) are
  matched as abbreviations. `show` matches any word that *starts with* `show`,
  so `sh run` is Sensitive and `showfoo` is Read. Every other verb must be
  spelled in full: `wr`, `rel`, `copy run start`, `sh ip int br` are Sensitive
  or Write, never the level the full spelling gets.
- **Platforms.** `CmdPlatform` has `CISCO_IOS`, `CISCO_NXOS`, `CISCO_ASA`,
  `ARUBA_CX`, `ARUBA_OS`, `HP_PROCURVE` (AOS-S), `PANOS` and `FORTIOS`, plus
  Comware, Junos, VyOS and MikroTik. There is no FortiSwitch platform. NX-OS
  and ASA run their own table and then fall through to IOS's, for exec and
  configuration lines alike.
- **`show` is Read with any arguments on every vendor**, including the ones
  that print secrets (section 4.1).

## 3. Placement rules

These decide every row in sections 5 to 8. Where a row looks surprising, one
of these is why.

1. **Read needs proof.** A command is Read only when every form of it reads
   and its output holds no credentials, keys or hashes; a read of secrets is
   Sensitive (section 4.1, Q1).
   A verb with a mixed subtree (PAN-OS `debug`, FortiOS `diagnose`, `test`)
   is Write or Sensitive by default, with its read-only subcommands named as
   Read.
2. **Session-local is Read.** Paging, terminal width, output format, the
   CLI's own pager and context navigation (`terminal length 0`,
   `set cli pager off`, `no page`, `changeto context`, `cd /md`, PAN-OS
   `edit` and `up`) change nothing on the device and nothing another user
   sees. Two exceptions. A setting that looks session-local but is saved in
   the device's configuration is Write: FortiOS `config system console` /
   `set output standard`, ASA `pager` in config mode. A session setting that
   turns off the device's own confirmation prompts is Write: NX-OS `terminal
   dont-ask`, AOS-CX `auto-confirm`, PAN-OS `set cli confirmation-prompt off`.
3. **The line is judged as written, not by its context**, because the
   classifier has no mode (section 2). A configuration line is placed by what
   it does in the worst context it can appear in: `shutdown` is Critical
   because it may be the uplink. Section 10 Q8 puts batch-level
   context on the list as a later improvement.
4. **Staged changes are Write; applying them is Critical.** Where the OS has
   a candidate configuration (PAN-OS and Panorama, NX-OS `configure session`,
   ArubaOS 8 Mobility Conductor pending changes, Instant `commit apply`,
   FortiOS workspace mode), editing the candidate is Write: it is undone with
   `revert` or `abort`. The commit is Critical: it is the moment the change
   reaches traffic, it is not undone by one command, and it gives the
   maintainer the posture "the assistant may prepare, I commit" at a Write
   ceiling. Where changes apply at once (IOS and IOS-XE, including under a
   `configure revert` timer, which is a dead-man rollback and not a
   candidate; AOS-CX; AOS-S; FortiOS outside workspace mode), the line itself
   carries the risk. One exception: a staged line that rule 8 covers (the
   management address, permitted IPs, admin accounts) is Critical where it
   is typed, as PAN-OS `set deviceconfig system ip-address` is today. The
   commit's card says only "commit", so the staged line is the one place the
   user can see the lock-out risk.
5. **Saving the running configuration is Write; replacing or erasing a saved
   or running configuration is Critical.** `write memory` and
   `copy running-config startup-config` are Write: they make the running
   state permanent and leave the running state unchanged. Copying anything
   *into* the running or startup configuration (by any name:
   `running-config`, `startup-config`, `system:running-config`,
   `nvram:startup-config`, `flash:config.text`), `configure replace`,
   rollback, `write erase` and `erase startup-config` are Critical.
6. **Removing a file from the device is Critical; adding one is Write.** A
   deleted image or backup cannot be recovered on the box. Writing a file
   (`copy tftp: flash:`) is Write, unless it targets the boot image slot or
   the configuration (rule 5, section 4.5). Logs follow the same line:
   deleting a persistent log store is Critical, clearing a RAM buffer Write.
7. **Anything that reboots, fails over, restarts a process, drops every
   session, VPN tunnel, routing adjacency or NAT entry, or takes a port down
   is Critical.** Clearing counters, logs held in RAM, a single ARP or MAC
   entry, or one user's session is Write.
8. **Anything that changes how the operator gets in is Critical**:
   management ACLs and trusted hosts, `line vty`, management interface
   addresses and gateways, management ports and VLANs, the SSH host key's
   removal, AAA method lists for logins and command authorisation, and any
   line that sets or removes an account's password or role. The classifier
   cannot tell a new account from the operator's own, so adding a user with a
   password is Critical too.
9. **Leaving the device, or running something the classifier cannot see, is
   at least Sensitive, and never lower than today.** `ssh`, `telnet`,
   `connect`, FortiOS `execute ssh`, Panorama `ssh host`, ArubaOS
   `mdconnect` and `logon`, ASA `failover exec` and `cluster exec` hand the
   command to another CLI; the classifier keeps judging later lines against
   the first device's platform, so it cannot vouch for them. Where today's
   rule already rates such a command Write (AOS-CX `ssh`, FortiOS `execute ha
   manage`, `execute batch`, IOS `event manager run`), it stays Write: an
   Sensitive ceiling would run it. A shell or interpreter on the device that
   can run any command with the operator's privilege is Critical (NX-OS `run
   bash` and `python`, AOS-CX `start-shell`, IOS `tclsh`, IOS-XE `request
   platform software system shell`). See Q10.
10. **Sending configuration or files off the box is Write with the secrets
    bit**: `copy running-config tftp:`, `scp export configuration`,
    `execute backup config`, `| redirect tftp:`. It changes nothing on the
    device but copies its secrets to another host.
11. **An abbreviation takes the worst level among the commands it can expand
    to on that platform, in any mode** (Δ, all vendors that accept
    abbreviations). The verb list a prefix is resolved against is the union
    of the exec verbs and the configuration keywords, because the classifier
    has no mode. On IOS a bare `sh` is therefore Critical (in interface
    configuration it is `shutdown`, which is why `no sh` is everyday
    shorthand), while `sh <word>` is `show` (in configuration mode `shutdown`
    takes no such word, and `show` is only valid there behind `do`). `rel` is
    Critical because it can be `reload`. A prefix the classifier cannot
    resolve against its verb list stays Sensitive. The verb lists in sections 5
    to 8 are what this needs.
12. **A line that stores a command to run later is judged as that command,
    and never lower than Write** (Δ): IOS EEM `action <n> cli command
    "<cmd>"`, `kron` `cli <cmd>`, `alias exec <name> <cmd>`, NX-OS
    `scheduler job` lines, FortiOS `config system auto-script` /
    `set script "<cmds>"`. Today the carrier line is Write or Sensitive and the
    stored `reload` or `write erase` inside it is never judged.

## 4. Cross-vendor edge cases

### 4.1 `show` commands that reveal secrets

Every vendor prints at least hashed passwords, and often reversible or
plain-text keys, in its configuration displays. Decision (Δ everywhere, Q1):
these are **Sensitive**, with the reason "reads stored secrets". They are
blocked at a Read ceiling and run at a Sensitive ceiling and above, with
Auto-approve where it is on. This is the first of the two kinds that
Sensitive covers: the classifier knows the command only reads, but will not
call a read of secrets provably harmless. A `| include` / `| grep` / `| match`
filter does not lower the level: `show run | include secret` is the most
direct way to read one, and the classifier cannot tell which filters are
safe, so `show run | include ospf` is Sensitive too. Reads that print no
secrets (`show ip route`, `show interfaces`, FortiOS `get`) stay Read.

| Vendor | Commands rated Sensitive | What they expose |
|---|---|---|
| IOS / IOS-XE | `show running-config`, `show startup-config`, `show archive config ...`, `show archive log config all` (typed secrets unless `hidekeys`), `show configuration`, `more system:running-config`, `more nvram:startup-config`, `more flash:config.text`, `more` of any `.cfg` file, `write terminal`, `show tech-support` (it embeds the running config), `show crypto isakmp key`, `show crypto keyring`, `show key chain`, `show snmp community`, `show snmp user`, `show history` | Type 7 (reversible), 5/8/9 hashes, IKE pre-shared keys and key-chain strings in clear, SNMP communities in clear, typed commands |
| NX-OS | `show running-config`, `show startup-config`, `show tech-support`, `show snmp community`, `show snmp user`, `show tacacs-server`, `show radius-server` (with `key`), `show key chain`, `show cli history` | Type 5/8 hashes, type 7 keys, SNMP communities |
| ASA | `more system:running-config` (keys **unmasked**), `show running-config` (keys masked, password hashes shown), `show startup-config`, `write terminal`, `show tech-support`, `show crypto ...` key displays, `show running-config all tunnel-group` | Pre-shared keys in clear (via `more`), hashes |
| PAN-OS / Panorama | `show config running` / `candidate` / `pushed-shared-policy` / `pushed-template` / `merged`, `show config saved <file>`, `show system state` (operational mode); configure-mode `show` of `mgt-config`, `deviceconfig`, `shared`, `template ... config` or the whole tree | `phash` password hashes, master-key-encrypted secrets (`-AQ==...`), RADIUS/LDAP bind secrets |
| FortiOS / FortiSwitchOS | **every `show`** (it only ever prints configuration, and the list of tables that hold secrets grows with every release), `get system admin`; `execute backup` (W+X), `execute tac report` | `ENC` values (reversible on older builds), admin password hashes, PSKs |
| AOS-CX | `show running-config [all]`, `show startup-config`, `show checkpoint <name>`, `show tech`, `show snmp community`, `show running-config ...` of `aaa`, `radius-server`, `tacacs-server` | Ciphertext secrets (reversible with the export key), SNMP communities in clear |
| AOS-S | `show running-config`, `show config`, `show config <file>`, `show tech`, `show snmp-server` (communities), `write terminal` | Plain-text secrets when `include-credentials` is set, hashes otherwise |
| ArubaOS 8 | `show running-config`, `show configuration effective ...`, `show configuration committed ...`, `show tech-support`, `show mgmt-user`, `show local-userdb` | Secrets masked as `******` unless `encrypt disable` is on (then in clear), hashes |

`encrypt disable` (ArubaOS) is itself **W+X** (Δ): it turns on the display of
every secret in clear for the session. The classifier cannot know it is on,
which is one more reason the ArubaOS configuration displays are Sensitive
whatever the session state.

### 4.2 `debug`

| Form | Level | Why |
|---|---|---|
| Cisco `debug ...` | C (today, kept) | Debugs on a busy router or switch can saturate the CPU and the console; `debug all` is the textbook outage |
| Cisco `undebug all`, `no debug all`, `u all` | W (today W), Δ for `u all` abbreviation | Changes state, but only ever reduces load. Kept at Write for consistency; see Q4 |
| PAN-OS `debug ...` | W by default, read-only subtrees R, restarts and resets C | The tree mixes counters (`debug dataplane pool statistics`), settings (`debug ... on/set`) and restarts (`debug software restart`, `debug swm revert`) |
| FortiOS `diagnose debug ...` | W (Δ, today R) | `diagnose debug enable` / `application X -1` / `flow` load the CPU and change console output |
| AOS-CX `debug ...` | W (Δ, today S) | Debug logging to buffer is light; a CPU-heavy destination is still only Write |
| AOS-S `debug ...` | W (Δ, today S) | Same |
| ArubaOS `logging level debugging ...` | W (Δ, today S) | Config change |

### 4.3 `clear`

`clear` is the verb that most often hides an outage. The split, the same for
every vendor:

| Critical (drops traffic, sessions or adjacencies, or deletes persistent logs) | Write (loses only counters, caches that relearn silently, RAM logs, or one user's session) |
|---|---|
| BGP/OSPF/OSPFv3/EIGRP/IS-IS/LDP neighbours or processes (except `soft`), the routing table (IPv4, IPv6, multicast), NAT translations, connections, crypto/VPN SAs, NHRP/DMVPN, `clear line`, `clear access-session` and `clear authentication sessions`, ASA `clear configure`, `clear xlate`, `clear conn`, `clear local-host`, `clear route`, `clear ospf process`, `clear eigrp neighbors`, `clear isakmp sa`, `clear ipsec sa`, `clear uauth`, PAN-OS `clear session all`, `clear log`, `clear vpn ...`, `clear user-cache all`, FortiOS `diagnose sys session clear`, `execute log delete`, ArubaOS `clear ap`, `aaa user delete all` | counters, statistics, ARP and MAC entries, `clear logging` (RAM buffer), access-list counters, DHCP bindings, a single PAN-OS session or User-ID entry, `clear ip bgp ... soft` |

### 4.4 Reboot, restart and failover

Critical everywhere, including scheduled forms (`reload in 10`,
`reload at`): the schedule is a reboot the assistant arranged. Cancelling one
(`reload cancel` on IOS and ASA; AOS-S `no reload`, which is already Write
today) is Write (Δ for IOS and ASA, where it is Read today, and for NX-OS,
where today's `reload` rule makes it Critical if the train has it). It
changes state (a pending reboot is a state), but only towards safety. HA
actions (`failover active`, `request high-availability state suspend`,
`execute ha failover set`, `execute ha disconnect`, `redundancy
force-switchover`, `vsf switchover`, `system switchover`, ASA `cluster master
unit` / `cluster remove unit`) are Critical.

### 4.5 Commit, save, copy

- **Commit** (PAN-OS `commit`, Panorama `commit-all`/push, NX-OS session
  `commit`, Instant `commit apply`, FortiOS `execute config-transaction
  commit`, Mobility Conductor `write memory` that pushes): **C** (rule 4).
  `validate full` / `configure session ... verify` / `check
  pending-changes`: **R**. (Today's PAN-OS rule also rates `commit validate`
  Read; that is not PAN-OS syntax and is harmless.)
- **Save** (`write memory`, `copy running-config startup-config`,
  `copy run start`, `wr`, `save config`): **W** (Δ for IOS/NX-OS/ASA
  `copy running-config startup-config`, which is Critical today while
  `write memory`, its equivalent, is Write). ArubaOS 8 `write memory` is the
  exception, Critical, because on a Conductor it is the commit (Q5).
- **Copy into the running or startup configuration** from anywhere other
  than the running config, under any of its names (rule 5): **C**, whatever
  trails the destination (`vrf mgmt`, `/noconfirm`) (Δ: today only a last
  word of exactly `running-config` or `startup-config` counts, so
  `nvram:startup-config`, `system:running-config`, `flash:config.text` and
  the `vrf` forms are Write or Sensitive).
- **Copy out of the box** (tftp, scp, ftp, sftp, http, usb): **W+X** for a
  configuration, **W** for other files.
- **Copy into a file on the box**: **W**. Into a boot image slot
  (`primary`, `secondary`, `system: partition N`) or anything else that
  decides what the next boot runs (`boot system`, `boot set-default`,
  `startup-default`, `config-register`, FortiOS `execute set-next-reboot`):
  **C**. A wrong image or boot setting is found at the next reload, when the
  device does not come back; today's IOS, NX-OS, ASA, AOS-S and ArubaOS rules
  already rate these Critical, and this keeps them so on every vendor. A line
  cannot tell whether the slot it writes is the one that boots next.
- **Copy of a file that the device then acts on** (AOS-S `copy <remote>
  command-file` runs it as CLI commands, `copy <remote> pub-key-file`
  installs login keys): **C**.

### 4.6 `delete`, `erase`, `format`, `squeeze`

Critical, with or without a device filesystem prefix (Δ: today `delete foo`
without `flash:` is Sensitive on Cisco, and `rmdir` is Sensitive in every form).
In configuration (FortiOS `delete`, `purge`; Cisco `no <object>` for
dependency-carrying objects) see each vendor. PAN-OS `delete` is Write only
when it names a candidate-configuration object (section 7.2); every other
PAN-OS `delete` acts at once and stays Critical.

### 4.7 `test`

`test` means different things per vendor, so it is per vendor:

- **PAN-OS** `test security-policy-match`, `nat-policy-match`,
  `pbf-policy-match`, `decryption-policy-match`, `qos-policy-match`,
  `dos-policy-match`, `routing fib-lookup`, `url`, `url-info-cloud`,
  `user-id ...` lookups, `data-filtering`: **R** (lookups). `test vpn
  ike-sa`, `test vpn ipsec-sa` (start negotiation), `test authentication`
  (sends credentials; failures can lock an account), `test
  scp-server-connection`, `test ... server-profile`, `test arp gratuitous`
  (transmits, rewriting neighbours' ARP caches), `test routing bgp ...
  refresh peer`: **W**. `test routing bgp ... restart peer` (bounces the BGP
  session; on PAN-OS this is how a peer is reset): **C**. Every other `test`:
  **S**.
- **Cisco** `test aaa group ...`, ASA `test aaa-server`: **W** (sends
  credentials). `test cable-diagnostics tdr`: **C** (takes the link down
  while it runs). `test crash` and every other `test` (hardware and platform
  diagnostics): **C**.
- **FortiOS** `diagnose test application <daemon> <n>`: **W**; the `99`
  form (restart the daemon) and `diagnose test application ... kill`
  variants: **C**. `diagnose test authserver`: **W**.
- **AOS-S** `test cable-diagnostics`: **C**.
- **ArubaOS** `aaa test-server ...`: **W** (sends credentials).
- **ASA** `packet-tracer input ...` (a simulated packet, no traffic): **R**
  (Δ: Sensitive today). Its `transmit` option (9.9 and later) sends the packet
  for real: **W**. PAN-OS `test` lookups are its equivalent.

### 4.8 `ping`, `traceroute` and friends

**R** on every vendor, with any arguments, including VRF/source/repeat/size
options and FortiOS `execute ping-options` / `execute traceroute-options`
(session-local, rule 2). They send probes but change no state. A very large
`repeat` count is a duration problem, not a state change. The same holds for
PAN-OS `ping`/`traceroute`, FortiOS `execute ping`/`ping6`/`traceroute`/
`tracert6`, AOS-S `link-test`, NX-OS `ping multicast`, Cisco `mtrace`.

### 4.9 Entering configuration mode

**W** (today W on IOS, NX-OS, ASA, AOS-CX, AOS-S, ArubaOS and FortiOS; kept).
Entering the mode changes nothing by itself, but it is the assistant
declaring that every following line is a change, and lines that would be
harmless reads in exec (`ip ...`, `interface ...`) are changes there. At a
Read or Sensitive ceiling the user sees the intent blocked once, at its start.
FortiOS `config <path>` is the same act and stays Write (Q7); read-only work
in a VDOM goes through `sudo <vdom> <command>` (section 8.1). Leaving (`end`,
`exit`, `Ctrl-Z`, FortiOS `end` / `next`, PAN-OS `exit`/`quit`): **R**. Note
that FortiOS `next` and `end` *apply* the pending `set` lines; those `set`
lines were already judged Write, so applying is not judged again
(section 8.1).

PAN-OS `configure` is the exception: it enters the candidate, and every
change there is staged (rule 4), so `configure` is **R** (Δ, Q2).

---

## 5. Cisco

All three Cisco rulesets share one table: NX-OS and ASA rate their own verbs
first and fall through to IOS's. An unmatched line is Sensitive.

### 5.1 IOS and IOS-XE: privileged exec (`#`)

User exec (`>`) is a subset: the same rows apply.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...`, `sh <word> ...`, `sho ...` | R | R (`sh`, `sho`: S) | Δ for the abbreviations, rule 11 |
| bare `sh`, `shu`, `shut` (no argument) | C | S | Δ. Rule 11: `shutdown` in interface configuration |
| `show` of the section 4.1 list, `more system:running-config`, `more nvram:startup-config`, `more flash:config.text`, `more <file>.cfg` | S | R | Δ (Q1). Prints hashes, type 7 passwords, IKE keys, key-chain strings, SNMP communities |
| `write terminal` | S | W | Δ (loosening). A display of the running config (Q1); today it shares `write memory`'s Write |
| `ping`, `traceroute`, `traceroute mac` | R | R | Section 4.8 |
| `mtrace` | R | S | Δ. Multicast traceroute |
| `terminal length / width / monitor / no monitor / exec ...` | R | R | Session-local (rule 2) |
| `enable` (bare or `enable 15`), `disable`, `exit`, `end`, `logout`, `quit` | R | R (`logout`, `quit`: S) | Δ for the last two. Mode change or leaving |
| `lock` | S | S | Prompts for a password and locks the line; not a clean read |
| `dir`, `pwd`, `cd`, `more <file>`, `verify`, `where`, `who`, `systat` | R | R (`pwd`, `cd`, `systat`: S) | Δ for the S ones. File and line listings |
| `disconnect` | R | S | Δ. Closes one of this line's own outgoing sessions |
| `telnet`, `ssh`, `connect`, `rlogin`, `resume` | S | S | Rule 9. Reason text to say "opens a session to another host" |
| `send` (message to other lines) | W | S | Δ. Writes to other users' terminals |
| `setup` | C | S | Δ. Interactive wizard that ends by replacing the configuration |
| `tclsh` | C | S | Δ. Rule 9: at privilege 15 it runs any exec or configuration command (`exec`, `ios_config`) |
| `event manager run ...` | W | W | Rule 9: runs an applet the classifier cannot see; kept at today's Write |
| `guestshell run ...` | S | S | Rule 9 |
| `guestshell enable` / `disable` / `destroy` | W / W / C | S | Δ. Destroy removes the container and its files |
| `configure terminal` (and every abbreviation down to `conf t`) | W | W | Section 4.9 |
| `configure confirm`, `configure revert timer ...` | W | W | Confirms or re-arms a pending rollback |
| `configure replace ...`, `configure revert now`, `configure memory`, `configure network`, `configure overwrite-network` | C | C / W / W / W / W | Δ for all but `replace`. Each merges or replaces the running config from a file |
| `write`, `write memory`, `wr`, `copy running-config startup-config`, `copy run start` | W | W / W / S / C / W | Δ. Rule 5: saving. Today `copy running-config startup-config` is Critical, its abbreviation Write and `write memory` Write |
| `write network`, `copy running-config\|startup-config <tftp:\|scp:\|ftp:\|http:\|...>` | W+X | W | Δ. Rule 10: sends the config off the box |
| `write erase`, `erase startup-config`, `erase nvram:`, `erase <fs>:` | C | C | Rule 5 |
| `write core` | C | C | Forces a core dump; CPU and memory stall |
| `factory-reset all\|config\|switch ...` | C | S | Δ. Wipes the device |
| `copy <anything> running-config\|startup-config\|system:running-config\|nvram:startup-config\|flash:config.text` (any trailing `vrf X`, `/noconfirm`) | C | C only when the last word is exactly `running-config` or `startup-config`; W otherwise | Δ for the other names and trailing words. Rule 5 |
| `copy <url> <fs>:<file>`, `copy <fs>: <fs>:` | W | W | Rule 6: adds a file |
| `delete`, `format`, `squeeze` | C | C with a filesystem prefix, S without | Δ for the no-prefix form. Rule 6 |
| `rmdir` | C | S | Δ. Rule 6 |
| `mkdir`, `rename` | W | S | Δ |
| `fsck` | W | S | Δ. Can repair, so it writes |
| `archive config` / `archive tar /create` | W | W | Writes an archive file |
| `archive tar /table` | R | W | Δ. Lists an archive |
| `archive tar /xtract` | W | W | Extracts files |
| `archive download-sw ...` | C | W | Δ. Installs an image, and reloads with `/reload` |
| `install add file X` (alone) | W | C | Δ (loosening). Only stages a package; nothing runs until `activate` |
| `install activate`, `install commit`, `install add ... activate`, `install rollback`, `install abort`, `install remove ...` | C | C (`rollback`, `abort`: S) | Δ for the S ones. Activate reloads; remove deletes packages (rule 6) |
| `software install ...` (IOS-XE 3.x syntax on 3650/3850; 16.x and 17.x use `install`) | C | S | Δ. Same as `install` |
| `request platform software package ...` | C | C (install) / W | Δ for non-install forms such as `clean` (deletes files) |
| `request platform software system shell` | C | W | Δ. A root shell on the IOS-XE host (rule 9) |
| `reload`, `reload in`, `reload at`, `reload slot X` | C | C | Section 4.4 |
| `reload cancel` | W | R | Δ. Section 4.4 |
| `redundancy force-switchover`, `redundancy reload peer\|shelf` | C | C | HA action |
| `hw-module ... reload\|reset\|stop\|shutdown\|power-off`, `microcode reload` | C | C (reload, reset, microcode) / S | Δ for the others. Takes hardware out of service |
| `hw-module ... start`, `hw-module beacon ...` | W | S | Δ |
| `service-module ... reset\|reload\|shutdown` | C | S | Δ |
| `commit replace`, `process restart` (IOS-XR forms that today's IOS rules carry) | C | C | Kept |
| `debug ...`, `debug all` | C | C | Section 4.2 |
| `undebug ...`, `no debug ...`, `u all`, `un all` | W | W (`u`, `un`: S) | Δ for the abbreviations (rule 11) |
| `clear counters`, `clear arp-cache`, `clear ip arp`, `clear mac address-table dynamic`, `clear logging`, `clear ip dhcp binding`, `clear access-list counters`, `clear cdp table`, `clear spanning-tree detected-protocols`, `clear port-security`, `clear errdisable`, `clear ip igmp group` | W | W | Section 4.3 |
| `clear ip bgp ... soft\|in\|out`, `clear bgp ... soft` | W | C | Δ (loosening). A soft refresh keeps the session up |
| `clear ip bgp *\|<peer>`, `clear bgp ...`, `clear ip ospf process`, `clear ip eigrp neighbors`, `clear isis *`, `clear ip route *`, `clear ip nat translation *`, `clear crypto ...` | C | C | Drops adjacencies, routes, NAT or tunnels |
| `clear ipv6 ospf process`, `clear ospfv3 ... process`, `clear ipv6 route *`, `clear ip mroute *`, `clear mpls ldp neighbor *`, `clear ip nhrp`, `clear dmvpn session`, `clear access-session`, `clear authentication sessions` | C | W | Δ. Same act for other protocols; the last two re-authenticate every 802.1X/MAB client |
| `clear line N`, `clear line vty N` | C | W | Δ. Kills a session, possibly the assistant's own |
| `clear interface X` | C | W | Δ. Resets the interface hardware; the link drops |
| `test aaa group ...` | W | S | Δ. Sends credentials to a server (section 4.7) |
| `test cable-diagnostics tdr ...`, `test crash`, any other `test` | C | C (crash) / S | Δ. Section 4.7 |
| `monitor capture X start\|stop\|clear\|export ...` | W | W | Creates or writes a capture buffer |
| `license smart register\|renew`, `license install` | W | W | |
| `license smart deregister`, `license clear` | C | W | Δ. Licensed features stop |
| `crypto key generate rsa ...` | W | W | Replaces the SSH host key if one exists; clients warn |
| `crypto key zeroize ...` | C | W | Δ. SSH stops working (rule 8); today Critical only on ASA |
| `crypto pki export ...` | W+X | W | Δ. Exports a private key (rule 10) |
| `crypto pki import\|authenticate\|enroll ...` | W | W | |
| `release dhcp <interface>` | C | S | Δ. May drop the management address (rule 8) |
| `renew dhcp <interface>` | W | S | Δ |
| `udld reset`, `dot1x re-authenticate ...` | W | S | Δ |
| `do <command>` (config mode) | as `<command>` | as `<command>` | Unchanged |
| Anything else | S | S | Unchanged |

### 5.2 IOS and IOS-XE: configuration mode

Each line is judged alone (rule 3). A recognised configuration keyword is
Write; the table names the lines that are Critical or that differ from today.
An unrecognised configuration line stays Sensitive, but the sub-mode keywords
that are Sensitive today and only ever configure (`description`, `speed`,
`duplex`, `mtu`, `bandwidth`, `permit`, `deny`, `remark`, `redistribute`,
`address-family`, `area`, `match`, `set`, `exec-timeout`, `name`, `ipv6`,
`standby`, `vrrp`, `cdp`, `lldp`, `udld`, `storm-control`, `object`,
`network-object`, `service-policy`, `tacacs server`, `radius server`, `vtp`)
become Write or Critical (Δ). This is a tightening: a Sensitive ceiling runs
Sensitive lines, so today these configuration lines run at a Sensitive ceiling
and after the change they do not (Q6).

| Line | Level | Today | Why |
|---|---|---|---|
| `end`, `exit`, `Ctrl-Z` | R | R | Leaves the mode |
| `shutdown` (any sub-mode) | C | C | Rule 7: may be the uplink or a BGP neighbour |
| `no shutdown` | W | W | |
| `no interface`, `no vlan`, `no router ospf\|eigrp\|bgp`, `no ip routing`, `no spanning-tree vlan`, `no username`, `no aaa ...`, `no line`, `no access-list`, `no ip access-list`, `no ip nat ...`, `no crypto ...`, `no standby`, `no vrrp`, `no hsrp`, `no enable ...` | C | C | Rule 7 / rule 8 |
| `no router rip\|isis\|...` (other routing protocols) | C | W | Δ. Same act as the three listed today |
| `no vrf definition`, `no vrf ...` | C | W | Δ. Drops every interface and route in the VRF |
| `no ip route 0.0.0.0 0.0.0.0 ...`, `no ipv6 route ::/0 ...` | C | W | Δ. Removing the default route can strand the session (rule 8) |
| `no ip route <other>` | W | W | |
| `ip default-gateway ...`, `no ip default-gateway` | C | W | Δ. The management gateway of a switch (rule 8) |
| `no neighbor X` | C | W | Δ. Drops the BGP session |
| `neighbor X shutdown` | C | S | Δ. Drops the BGP session |
| `neighbor X remote-as ...` and other `neighbor` lines | W | S | Δ |
| `passive-interface default` | C | S | Δ. Drops every IGP adjacency at once |
| `passive-interface <if>` | W | S | Δ |
| `spanning-tree mode ...` | C | W | Δ. Every VLAN reconverges |
| `vtp mode ...`, `vtp domain ...` | C | S | Δ. A VTP server or domain change can wipe the VLAN database |
| `switchport trunk allowed vlan <list>`, `... remove`, `... except`, `... none` | C | W | Δ. The bare form *replaces* the allowed list: the classic trunk outage |
| `switchport trunk allowed vlan add ...`, `switchport mode ...` | W | W | `switchport mode` on an uplink is also an outage; a line cannot tell (Q8) |
| `no switchport` | C | W | Δ. Turns the port into a routed port and drops its layer-2 configuration |
| `default interface X` | C | C | Wipes the interface's configuration |
| `default <other>` | W | S | Δ |
| `aaa new-model`, `aaa authentication ...`, `aaa authorization ...` | C | W | Δ. Rule 8 |
| `aaa accounting ...`, `aaa group server ...`, `tacacs-server`, `radius-server` | W | W | |
| `tacacs server X`, `radius server X` (and their sub-lines) | W | S | Δ. Only the hyphenated forms are rated today |
| `enable secret`, `enable password` | C | W | Δ. Rule 8 |
| `username X ... secret\|password ...`, `username X privilege ...` | C | W | Δ. Rule 8: cannot tell a new account from the operator's own |
| `line vty ...`, `line console ...` | W | W | Enters the sub-mode |
| `transport input ...`, `access-class ...`, `login ...`, `password ...` (line sub-mode) | C | S | Δ. Rule 8: how the operator gets in |
| `no login` | C | W | Δ. Rule 8 |
| `ip ssh ...`, `ip http server` | W | W | |
| `no ip ssh ...`, `no ip http secure-server` | C | W | Δ. Rule 8 |
| `crypto key zeroize ...` | C | W | Δ |
| `ip access-group ...`, `ip access-list ...` entries | W | W | A line cannot tell the management interface; see Q8 |
| `ip address ...`, `no ip address` | W | W | Same caveat |
| `boot system ...` | C | C | Next boot image |
| `config-register ...` | C | S | Δ. `0x2142` ignores the startup config at the next boot |
| `power inline never` | C | W | Δ. Cuts PoE: phones and APs drop |
| `power inline auto\|static ...` | W | W | |
| `action <n> cli command "<cmd>"` (EEM applet), `cli <cmd>` (kron policy list), `alias exec <name> <cmd>` | worst of W and `<cmd>` | S / S / S | Δ. Rule 12 |
| `event manager applet ...`, `kron ...`, `alias ...` | W | W / S / S | Δ for `kron` and `alias` |
| `interface ...`, `interface range ...`, `vlan ...`, `router ...`, `ip route ...`, `hostname`, `banner`, `logging ...`, `ntp ...`, `clock ...`, `snmp-server ...`, `service ...`, `policy-map`, `class-map`, `route-map`, `prefix-list`, `object-group`, `crypto map\|isakmp\|ipsec\|ikev2 ...`, `track`, `key chain`, `key ...`, `channel-group`, `license boot level`, `errdisable`, `archive`, `network`, `tunnel ...`, `mac ...`, `boot ...` (other than `system`), `privilege ...`, `ip vrf forwarding`, `vrf forwarding` | W | W | Configuration |
| `do <exec command>` | as the exec command | as the exec command | Unchanged |

### 5.3 NX-OS

Everything in 5.1 and 5.2 applies; these rows add or override.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show` of the section 4.1 list | S | R | Δ. Q1 |
| `sh <word> ...` | R | S | Δ, rule 11 (bare `sh` is Critical as on IOS) |
| `terminal dont-ask` | W | R | Δ. Turns off the device's own confirmation prompts for every later command (rule 2) |
| `terminal length\|width\|...` (other) | R | R | |
| `switchto vdc X`, `switchback` | R | W / S | Δ. Context navigation on the same box (rule 2) |
| `sleep`, `where`, `cd`, `pwd`, `dir` | R | S / R | Δ for `sleep`, `cd`, `pwd` |
| `ethanalyzer local interface ...` (to screen) | R | S | Δ. Captures control-plane traffic to the terminal |
| `ethanalyzer ... write <file>` | W | S | Δ |
| `tac-pac ...` | W | S | Δ. Writes a file |
| `run bash ...` | C | C | Rule 9: a shell that can `sudo` |
| `python`, `python3`, `source <file>`, `tclsh` | C | S | Δ. Rule 9: interpreters with the CLI's full privilege |
| `guestshell run ...` | S | S | Rule 9 |
| `guestshell destroy` / `enable` / `disable` / `reboot` | C / W / W / W | C / W / S / S | Δ for `disable`, `reboot` (container only) |
| `attach module N`, `attach fex N` | C | C (`module`) / S | Δ for `fex`. A line-card shell with its own reload commands |
| `reload`, `reload module N` | C | C | |
| `factory-reset ...`, `install reset` | C | S | Δ. Wipes the switch |
| `install all ...`, `install activate\|deactivate\|commit\|remove ...` | C | C | System upgrade |
| `install add ...` (alone) | W | C | Δ (loosening). Stages a patch |
| `boot nxos ...` | C | C | Next boot image (kept) |
| `system switchover` | C | C | Supervisor failover |
| `system mode maintenance ...` | C | S | Δ. Isolates the switch from the network (GIR) |
| `no system mode maintenance` | C | W | Δ. Returns it to the network: a reconvergence |
| `system jumbomtu ...`, other `system ...` | W | S | Δ |
| `restart ospf\|bgp\|eigrp\|isis\|pim ... <tag>` | C | S | Δ. Restarts a routing process (rule 7) |
| `checkpoint <name>`, `checkpoint file ...` | W | W | Creates a snapshot |
| `rollback running-config checkpoint\|file ...` | C | C | Replaces the running config |
| `clear checkpoint database`, `no checkpoint <name>` | C | W / W | Δ. Deletes saved snapshots (rule 6) |
| `configure session <name>` | W | W | Enters a staged session (rule 4) |
| `verify` (in a session) | R | R | Validates the session |
| `commit` (in a session) | C | S | Δ. Rule 4 |
| `abort` (in a session) | R | S | Δ. Discards the staged session |
| `copy running-config startup-config`, `copy run start` | W | C / W | Δ (loosening for the long form). Rule 5 |
| `write erase`, `write erase boot\|debug`, `init system` | C | C / C / S | Δ for `init system`. Factory wipe |
| `delete bootflash:...`, `delete` without a prefix | C | C / S | Δ for the no-prefix form |
| `out-of-service module`, `poweroff module`, `purge module` | C | C | |
| `no poweroff module N` | W | W | |
| `feature X`, `vdc ...` | W | W | |
| `no feature X` | C | C | Discards the feature's whole configuration |
| `no vdc X` | C | W | Δ. Deletes a VDC and everything in it |
| `vpc role preempt`, `no vpc ...` | C | C | |
| `vpc domain ...`, `peer-keepalive ...`, `peer-link` | W | S | Δ |
| `no vrf context ...` | C | C | |
| `scheduler job name X` sub-lines (the stored commands) | worst of W and the command | S | Δ. Rule 12 |
| `test ...` | C | S | Δ. Section 4.7 |
| `\| email ...` | W+X | W | Δ. Mails the output off the box (rule 10) |
| `> bootflash:...`, `>> ...`, `\| redirect\|tee\|append\|save ...` | W | W | Writes a file |

### 5.4 ASA

Everything in 5.1 and 5.2 applies (ASA falls through to IOS for exec and
configuration lines), with these rows. ASA multi-context: `changeto` is
navigation; a context's configuration is the same rows.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show running-config`, `show startup-config`, `more system:running-config`, `show tech-support`, `write terminal` | S | R / R / R / R / W | Δ (Q1). `more system:running-config` shows keys unmasked |
| `packet-tracer input ...` | R | S | Δ. Simulated packet, no traffic sent |
| `packet-tracer input ... transmit` | W | S | Δ. Sends the packet for real (9.9 and later) |
| `changeto context X`, `changeto system` | R | S | Δ. Rule 2 |
| `terminal pager 0` | R | R | Session-local |
| `pager ...` (config) | W | S | Δ. Saved in the configuration (rule 2) |
| `capture X ...`, `no capture X`, `clear capture X` | W | W | Capture buffer |
| `copy /pcap capture:X <url>` | W+X | W | Δ. Packets may hold credentials |
| `test aaa-server ...`, `test sso-server ...` | W | S | Δ. Sends credentials |
| `test regex ...` | R | S | Δ |
| `failover active`, `no failover active`, `failover reload-standby`, `failover reset` | C | C | HA action |
| `failover exec mate\|active\|standby ...` | S | S | Δ (reason). Runs a command on another unit (rule 9) |
| `no failover` | C | C | Disables HA |
| `failover lan\|link\|interface ...` (config) | W | S | Δ |
| `cluster exec ...` | S | S | Rule 9: runs a command on every unit |
| `cluster master unit X`, `cluster remove unit X` | C | S | Δ. HA action |
| `cluster ...` (other configuration) | W | S | Δ |
| `write standby` | W | W | Syncs the standby to the active's running config |
| `write memory [all]` | W | W | |
| `write net ...` | W+X | W | Δ |
| `write erase` | C | C | |
| `restore ...` | C | S | Δ. Replaces the configuration (and certificates) from a backup |
| `reload`, `reload quick\|noconfirm\|save-config\|in\|at` | C | C | |
| `reload cancel` | W | R | Δ |
| `configure factory-default`, `firewall transparent`, `no firewall transparent`, `mode multiple\|single` | C | C / S / W / S | Δ for the last three. Each erases the configuration |
| `boot system\|config ...`, `upgrade ...` | C | C | Next boot image or config |
| `hw-module module N reset` | C | C | Kept |
| `asdm image ...` | W | S | Δ |
| `clear configure <anything>` | C | C | Wipes that feature's configuration |
| `clear xlate`, `clear conn`, `clear local-host` | C | C / C / W | Δ for `local-host`: drops every connection of a host |
| `clear route`, `clear ospf process`, `clear eigrp neighbors`, `clear isakmp sa`, `clear ipsec sa`, `clear uauth` | C | W | Δ. ASA spells these without `ip`, so today's IOS rules miss them |
| `clear crypto ...`, `vpn-sessiondb logoff all\|protocol\|tunnel-group ...` | C | C | Drops VPNs |
| `vpn-sessiondb logoff name\|index\|ipaddress ...` | W | C | Δ (loosening). One user (rule 7) |
| `clear crashinfo`, `clear asp drop`, `clear threat-detection ...`, `clear shun`, `clear counters`, `clear logging buffer` | W | W | |
| `shun <ip> ...` | C | W | Δ. Blocks a host, possibly the operator's |
| `no shun ...` | W | W | |
| `crypto key zeroize ...` | C | C | |
| `crypto ca export ...` | W+X | W | Δ. Exports a private key |
| `ssh <net> <mask> <if>`, `http ...`, `telnet <net> ...` (config) | W | S / S / S | Δ. Grants management access |
| `no ssh ...`, `no http ...`, `no telnet ...` | C | W | Δ. Rule 8 |
| `aaa authentication ...`, `aaa authorization command\|exec ...` | C | W | Δ. Rule 8 |
| `enable password ...`, `passwd ...`, `password ...`, `username X password ...` | C | W / S / S / W | Δ. Rule 8 |
| `no access-group`, `no nat`, `no object-group`, `no route`, `no tunnel-group`, `no nameif`, `no context` | C | C | |
| `no object ...` | C | W | Δ. Consistent with `no object-group` |
| `object network\|service ...` and its sub-lines (`host`, `subnet`, `range`, `nat`, `service`) | W | S | Δ |
| `same-security-traffic`, `icmp`, `inspect`, `threat-detection`, `prompt`, `call-home` | W | S | Δ |
| `nat`, `access-group`, `access-list`, `object-group`, `route`, `tunnel-group`, `group-policy`, `crypto ...`, `aaa accounting ...`, `policy-map`, `service-policy`, `security-level`, `nameif`, `interface`, `perfmon`, `dhcpd`, `webvpn`, `ssl` | W | W | Configuration |

---

## 6. Aruba

Three rulesets: `ARUBA_CX` (AOS-CX switches), `HP_PROCURVE` (AOS-S, the
ProCurve / ProVision line now sold as Aruba 2530 to 5400R) and `ARUBA_OS`
(ArubaOS 8 Mobility Controllers, Mobility Conductor, Instant APs). None has an
abbreviation rule today: `sh run`, `conf t`, `wr mem` are Sensitive on all
three (Δ: rule 11). AOS-CX has `do` in configuration mode, and today's AOS-CX
rules do not look through it (`do show ...` is Sensitive); Δ: judge
`do <command>` as `<command>`, as on IOS. AOS-S and ArubaOS 8 have no `do`:
`show` works in their configuration contexts as it is.

### 6.1 AOS-CX: manager exec (`#`)

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show` of the section 4.1 list | S | R | Δ. Q1 |
| `ping`, `ping6`, `traceroute`, `traceroute6` | R | R / S / R / S | Δ for the IPv6 forms |
| `page`, `terminal-monitor` | R | S | Δ. Session-local |
| `no page`, `no terminal-monitor` | R | W | Δ. Session-local |
| `enable`, `disable`, `exit`, `end`, `top cpu\|memory`, `diff ...`, `less ...`, `dir` | R | R | |
| `list` | R | S | Δ |
| `diag-dump <feature> basic` | R | S | Δ. Collects diagnostics to the screen |
| other `diag ...`, `diagnostic ...` | S | S | Hardware diagnostics vary by platform; left Sensitive |
| `ssh <host>` | W | W | Rule 9; kept at today's Write (today it matches the `ssh server` configuration rule). Reason text to change |
| `telnet <host>` | S | S | Rule 9 |
| `start-shell` | C | C | Rule 9: a Linux shell |
| `repeat` | S | S | Re-runs an earlier command the classifier does not see |
| `auto-confirm` | W | S | Δ. Turns off the switch's confirmation prompts (rule 2) |
| `configure`, `configure terminal`, `config`, `conf t` | W | W (abbreviations: S) | Section 4.9 |
| `write memory`, `copy running-config startup-config` | W | W | Rule 5 |
| `copy running-config checkpoint <name>` | W | S | Δ. Creates a checkpoint |
| `copy checkpoint <name> running-config`, `copy checkpoint <name> startup-config`, `copy <url> running-config [vrf X]`, `copy <url> startup-config [vrf X]`, `copy startup-config running-config` | C | C (only when `running-config` is the last word) / W for `startup-config` | Δ for the `vrf` forms and for copies into `startup-config`. Rule 5 |
| `copy running-config\|startup-config\|checkpoint X <url> [vrf X]`, `copy show-tech <url>`, `copy command-output "..." <url>`, `copy support-files ...` | W+X | S | Δ. Rule 10 |
| `copy core-dump ...`, `copy diag-dump ...` | W | S | Δ |
| `copy <url> primary\|secondary [vrf X]` | C | S | Δ. Writes a boot image slot (section 4.5) |
| `checkpoint diff ...` | R | R | |
| `checkpoint auto <minutes>`, `checkpoint auto confirm`, `checkpoint post-configuration ...` | W | W | `checkpoint auto` is a safety net: it rolls back unless confirmed |
| `checkpoint rollback ...` | C | C | Replaces the running config |
| `erase checkpoint <name>\|all` | C | S | Δ. Rule 6 |
| `erase startup-config`, `erase all zeroize` | C | C | Rule 5 |
| `delete flash...` | C | C | Kept |
| `boot system [primary\|secondary]`, `boot set-default ...`, `boot fabric-module\|line-module ...` | C | C | `boot system` is the reboot command on AOS-CX |
| `reload`, `reboot` | C | C | Not AOS-CX commands; today's rule is harmless and kept |
| `redundancy switchover`, `vsf switchover`, `vsf member N reboot`, `vsx update-software ...` | C | C / S / S / C | Δ for the VSF forms. HA action |
| `debug ...`, `debug destination ...` | W | S | Δ. Section 4.2 |
| `no debug all` | W | W | |
| `clear arp`, `clear lldp ...`, `clear mac-address-table`, `clear interface X statistics`, `clear counters`, `clear dhcp-snooping ...` | W | W (arp, lldp) / S | Δ for the S ones |
| `clear events` | W | S | Δ. Check on a switch whether the event log persists across reboots; if it does, Critical (rule 6) |
| `clear ip route all`, `clear bgp *\|<peer>`, `clear ip ospf neighbors`, `clear port-access clients ...` | C | C (`ip route all`) / S | Δ. Drops adjacencies or re-authenticates every port client |

### 6.2 AOS-CX: configuration mode

| Line | Level | Today | Why |
|---|---|---|---|
| `end`, `exit` | R | R | |
| `shutdown` | C | C | |
| `no shutdown` | W | W | |
| `no interface`, `no vlan ...` (including `no vlan trunk allowed`, `no vlan access`), `no vrf`, `no router bgp\|ospf\|ospfv3`, `no user`, `no aaa`, `no vsx`, `no stacking`, `no spanning-tree` | C | C | |
| `no vsf member N` | C | W | Δ. Removes and resets a stack member |
| `vlan trunk allowed ...` | C | W | Δ. A trunk allows all VLANs by default, and the first explicit `vlan trunk allowed` replaces "all" with the list given; later uses add. A line cannot tell which use it is |
| `vlan trunk native ...`, `vlan access ...` | W | W | |
| `no ssh server vrf ...`, `no https-server vrf ...`, `aaa authentication login ...`, `no ip route 0.0.0.0/0 ...` | C | W | Δ. Rule 8 |
| `user X password\|group ...` | C | W | Δ. Rule 8 |
| `spanning-tree mode ...` | C | W | Δ |
| `no access-list ...` | C | W | Δ. Removes every entry; the interfaces it was applied to change behaviour at once |
| `no apply access-list ...` | W | W | Removes one binding; same as IOS `no ip access-group` (a line cannot tell the management interface, Q8) |
| `no power-over-ethernet` (interface) | C | W | Δ. Cuts PoE, as IOS `power inline never` |
| `ssh server vrf ...`, `https-server vrf ...`, `interface`, `vlan`, `router`, `ip`, `radius-server`, `aaa`, `hostname`, `ntp`, `mirror`, `banner`, `snmp-server`, `sflow`, `lag`, `lacp`, `spanning-tree`, `vrf`, `dhcp-server` | W | W | Configuration |
| `tacacs-server`, `access-list`, `apply access-list`, `logging`, `clock`, `description`, `name`, `vsx` sub-lines, `vsx-sync` | W | S | Δ |
| other `no ...` | W | W | |

### 6.3 AOS-S (ProCurve / ProVision): manager exec

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show` of the section 4.1 list | S | R | Δ. Q1 |
| `write terminal` | S | W | Δ (loosening). A display of the running config (Q1) |
| `ping`, `traceroute`, `link-test` | R | R / R / S | Δ for `link-test` |
| `page`, `terminal length\|width ...` | R | R | |
| `no page` | R | W | Δ. Session-local |
| `exit`, `logout`, `end` | R | R | |
| `enable` | W | S | Δ. Enters manager mode in exec, but brings a port up in interface context; the worse wins (rule 3) |
| `dir`, `getmib`, `walkmib` | R | R | |
| `menu` | S | R | Δ (tightening). Opens the menu interface, where every later keystroke can change or reboot the switch unseen |
| `setup` | C | S | Δ. Wizard that rewrites the configuration |
| `telnet`, `ssh` | S | S | Rule 9 |
| `setmib` | W | W | |
| `configure` | W | W | |
| `write memory` | W | W | |
| `erase ...` (any) | C | C | `erase startup-config`, `erase all`, `erase flash primary` |
| `delete <file>` | C | C | |
| `factory-reset` | C | C | Kept |
| `startup-default ...` | C | S | Δ. Chooses the config file of the next boot |
| `reload`, `reload after\|at ...`, `boot ...` (any) | C | C | Section 4.4 |
| `no reload` (cancels a scheduled reload) | W | W | Section 4.4 |
| `copy tftp\|sftp\|scp\|usb\|xmodem ...` into `startup-config`, `flash primary\|secondary`, `command-file`, `config <name>`, `pub-key-file` | C | C (tftp, xmodem, usb) / W (sftp, scp) | Δ for sftp and scp. Rule 5 and section 4.5: a command file runs as CLI, a public-key file installs a login key |
| `copy running-config\|startup-config\|config X tftp\|sftp\|usb ...` | W+X | W | Δ. Rule 10 |
| `copy config X config Y`, `copy flash flash ...`, `copy crash-data\|crash-log\|event-log\|command-output ...` | W | W | |
| `password manager\|operator ...`, `password clear`, `no password` | C | W / C / C | Δ for `manager\|operator`. Rule 8 |
| `kill [n]` | C | W | Δ. Ends other sessions; bare `kill` ends all of them |
| `crypto key generate ssh ...` | W | S | Δ |
| `crypto key zeroize ...`, `crypto host-cert zeroize` | C | S | Δ. Rule 8 |
| `clear arp`, `clear statistics ...`, `clear logging`, `clear intrusion-flags`, `clear mac-address ...` | W | S | Δ |
| `debug ...` | W | S | Δ |
| `no debug ...` | W | W | |
| `test cable-diagnostics ...` | C | S | Δ. The link drops while it runs |
| `redundancy switchover`, `vsf member N remove\|reboot`, `stacking member N remove\|reboot` | C | S | Δ |
| `chassislocate ...` | W | S | Δ |

### 6.4 AOS-S: configuration mode

| Line | Level | Today | Why |
|---|---|---|---|
| `end`, `exit` | R | R | |
| `interface X disable`, `disable` (port context) | C | C / S | Δ for the bare form |
| `interface X enable` | W | W | |
| `no vlan`, `no interface`, `no spanning-tree`, `no router`, `no password`, `no aaa`, `no snmp-server`, `no ip routing` | C | C | |
| `no trunk ...`, `no ip default-gateway`, `no ip authorized-managers`, `no ip ssh`, `no telnet-server`, `no web-management` | C | W | Δ. Rule 7 / rule 8 |
| `ip authorized-managers ...`, `aaa authentication ... login ...`, `ip default-gateway ...`, `management-vlan ...` | C | W / W / W / S | Δ. Rule 8: `management-vlan` restricts management to one VLAN |
| `no interface X power-over-ethernet` | C | W | Δ. Cuts PoE |
| `include-credentials` | W+X | S | Δ. Makes every later configuration display print secrets in clear |
| `password ...` | C | W | Δ. Rule 8 |
| `vlan X untagged\|tagged ...`, `trunk ...`, `ip address ...`, `ip route ...`, `hostname`, `snmp-server`, `aaa`, `radius-server`, `tacacs-server`, `spanning-tree`, `time`, `sntp`, `logging`, `qos`, `lldp`, `stack` | W | W | Configuration |
| `loop-protect`, `port-security`, `mirror-port`, `banner`, `console`, `web-management`, `timesync`, `stacking` | W | S | Δ |
| other `no ...` | W | W | |

### 6.5 ArubaOS 8: controllers, Mobility Conductor, Instant

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show` of the section 4.1 list | S | R | Δ. Q1 |
| `encrypt disable` | W+X | S | Δ. Section 4.1 |
| `encrypt enable` | W | S | Δ |
| `paging` | R | S | Δ. Session-local |
| `no paging` | R | W | Δ. Session-local |
| `ping`, `traceroute`, `enable`, `disable`, `exit`, `end` | R | R | |
| `cd /md/...`, `cd /mm`, `pwd` | R | S | Δ. Mobility Conductor hierarchy navigation |
| `mdconnect`, `logon <ip>`, `ssh`, `telnet` | S | S | Rule 9: from the Conductor to a managed device's CLI |
| `configure terminal` | W | W | |
| `write memory` | C | W | Δ (Q5). On a Conductor it commits the pending changes and pushes them to managed devices (rule 4); one platform covers both |
| `write erase`, `write erase all` | C | C | |
| `reload`, `reboot`, `halt`, `factory-reset`, `shutdown`, `disable-ap`, `convert-aos-ap` | C | C (`reboot`: S) | Δ for `reboot` |
| `apboot ...`, `ap-regroup ...`, `apflash ...`, `ap wipe ...`, `reprovision ap-name ...` | C | C / W / S / C / S | Δ for `ap-regroup`, `apflash`, `reprovision`: each reboots APs |
| `ap-rename ...`, `provision-ap` | W | W | |
| `aaa user delete all` | C | W | Δ. Drops every wireless user |
| `aaa user delete <mac\|ip\|name>` | W | W | One user |
| `aaa test-server ...` | W | W | Sends credentials (section 4.7) |
| `aaa authentication mgmt ...` and its sub-lines | C | W | Δ. Rule 8 |
| `process restart <name>` | C | S | Δ |
| `clear ap ...`, `clear gap-db`, `clear datapath session` | C | C | |
| `clear arp`, `clear counters`, other `clear ...` | W | S | Δ |
| `copy tftp\|ftp\|scp\|usb: ... system: partition N` | C | C | Boot image slot |
| `copy flash: <file> tftp\|ftp\|scp: ...` | W (+X for a configuration or backup file) | S | Δ |
| `copy tftp\|ftp\|scp: ... flash: ...` | W | S | Δ |
| `boot system partition N` | C | S | Δ. Section 4.5 |
| `backup flash` | W | W | |
| `restore flash` | C | W | Δ. Replaces the flash contents and configuration |
| `local-userdb add\|del`, `license add\|del` | W / C | W / C | |
| `whitelist-db cpsec\|rap add\|del ...` | W / C | S / S | Δ. Today's `whitelist-db del` rule never fires: the real syntax has `cpsec` or `rap` as the second word |
| `crypto-local ... zeroize` | C | C | |
| `crypto-local pki ...`, `crypto ...` | W | S | Δ |
| `mgmt-user <name> <role> ...` | C | S | Δ. Rule 8 |
| `no mgmt-user ...` | C | W | Δ. Rule 8 |
| `cluster reset` | C | C | |
| `database synchronize` | W | W | |
| `logging level debugging ...` | W | S | Δ |
| Instant: `commit apply`, `commit apply no-save` | C | S | Δ. Rule 4: pushes the staged configuration to every AP in the cluster |
| configuration lines (`wlan`, `ap-group`, `virtual-ap`, `aaa`, `user-role`, `interface`, `ip`, `vlan`, `hostname`, `ntp`, `snmp-server`, `firewall`, `ids`, `wids`, `upgrade-profile`, `master-redundancy`, `papi-security`, ...) | W | W | Configuration |
| `rf ...`, `vrrp ...`, `controller-ip ...`, `clock ...`, `logging ...` | W | S | Δ |
| `no vrrp`, `no user-role`, `no aaa profile`, `no wlan ssid-profile` | C | C | |
| other `no ...` | W | W | |

---

## 7. Palo Alto PAN-OS and Panorama

One ruleset (`PANOS`) covers firewalls and Panorama. PAN-OS has an
operational mode (`>`) and a configure mode (`#`) that edits the candidate
configuration; nothing in configure mode reaches traffic until `commit`
(rule 4). The classifier does not know the mode, so a verb that exists in
both (`show`, `set`, `delete`) is placed by its arguments where they differ.

Today every `show` is Read, `commit` and `delete` are Critical, `set` is
Write, `test` is Read with any arguments, `scp export` is Read, and any
`request` no rule names is Write.

### 7.1 Operational mode

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show config running\|candidate\|pushed-shared-policy\|pushed-template\|merged\|saved ...`, `show system state ...` | S | R | Δ (Q1). `phash` hashes and master-key-encrypted secrets |
| `less ...`, `tail [follow yes] ...`, `grep mp-log\|dp-log ... pattern ...`, `find ...`, `diff ...`, `view-pcap ...`, `netstat ...` | R | R (`grep`, `view-pcap`, `netstat`: S) | Δ for the S ones. `tail follow yes` never returns but changes nothing |
| `tcpdump ...` | W | S | Δ. Captures management traffic to a file |
| `ping ...`, `traceroute ...`, `nslookup ...` | R | R | |
| `test security-policy-match\|nat-policy-match\|pbf-policy-match\|decryption-policy-match\|qos-policy-match\|dos-policy-match\|routing fib-lookup\|url\|url-info-cloud\|data-filtering ...`, `test user-id ...` lookups | R | R | Lookups (section 4.7) |
| `test vpn ike-sa\|ipsec-sa ...`, `test authentication ...`, `test scp-server-connection ...`, `test ... server-profile ...`, `test arp gratuitous ...`, `test routing bgp ... refresh peer ...` | W | R | Δ (tightening). Starts negotiation, sends credentials, or transmits |
| `test routing bgp ... restart peer ...` | C | R | Δ (tightening). Bounces a BGP session (rule 7) |
| other `test ...` | S | R | Δ (tightening). Read only once known to be a lookup (rule 1) |
| `set cli ...` | R | R | Session-local |
| `set cli confirmation-prompt off` | W | R | Δ. Turns off the device's own confirmation prompts (rule 2) |
| `set system setting target-vsys ...` | R | W | Δ. Chooses the vsys this session's commands address |
| `set system setting ...` (other), `set session ...`, `set clock ...`, `set data-access-password ...` | W | W | Runtime settings |
| `set password` | C | W | Δ. Changes this admin's own password (rule 8) |
| `set ssh service-restart mgmt` | C | W | Δ. Restarts the management SSH service the session runs on |
| `configure` | R | W | Δ (Q2). Rule 4: enters the candidate |
| `exit`, `quit` | R | R | |
| `ssh host ...` | S | S | Rule 9 |
| `scp export\|tftp export ... configuration\|log-file\|tech-support\|logdb\|device-state\|...` | W+X | R (scp) / S (tftp) | Δ (tightening). Rule 10: today `scp export` of the configuration runs at a Read ceiling |
| `scp import\|tftp import ...` | W | W / S | Δ for tftp. Adds a file (software, content, certificate, configuration to the saved list) |
| `request license info`, `request support info\|check`, `request system software info\|check`, `request content\|anti-virus\|wildfire\|global-protect-clientless-vpn upgrade info\|check`, `request password-hash ...` | R | R (license, support info) / W | Δ for the W ones. Lookups |
| `request system software download ...`, `request content\|anti-virus\|wildfire upgrade download ...`, `request url-filtering update`, `request system external-list\|fqdn refresh ...`, `request commit-lock\|config-lock add\|remove`, `request certificate generate\|import ...`, `request license fetch\|activate ...`, `request tech-support dump`, `request stats dump`, `request device-registration ...`, `request authkey ...`, `request dhcp client management-interface renew` | W | W | |
| `request restart system\|software\|dataplane ...`, `request shutdown system`, `request system private-data-reset`, `request system software install ...`, `request content\|anti-virus\|wildfire upgrade install ...`, `request plugins install ...`, `request high-availability state ...`, `request high-availability sync-to-remote ...`, `request license deactivate ...`, `request certificate delete ...`, `request vpn ipsec-sa\|ike-sa ... clear` | C | C | Reboot, restart, wipe, install, HA, licence loss; the last is kept from today's rules |
| `request global-protect-gateway client-logout ...` | W | C | Δ (loosening). One user (rule 7), as ASA `vpn-sessiondb logoff name` and FortiOS `execute vpn sslvpn del-tunnel` |
| `request master-key ...` | C | W | Δ. A lost master key leaves every encrypted secret undecryptable |
| `request plugins uninstall ...`, `request system raid remove ...` | C | W | Δ. Removes software and its configuration; removes a disk |
| `request dhcp client management-interface release` | C | W | Δ. Drops the management address (rule 8), as IOS `release dhcp` |
| other `request ...` | W | W | |
| `clear session all [filter ...]`, `clear log <type>`, `clear dos-block-table`, `clear vpn ike-sa\|ipsec-sa ...`, `clear user-cache all`, `clear user-cache-mp all` | C | C (session all, log, dos-block-table) / W | Δ for the VPN and User-ID forms. Drops tunnels or User-ID mappings, so user-based rules stop matching |
| `clear session id N`, `clear user-cache ip X`, `clear counter ...`, `clear arp ...`, `clear mac ...`, `clear ndp ...`, `clear dhcp lease ...` | W | W | |
| `debug ... show ...`, `debug dataplane pool statistics`, `debug log-receiver statistics` | R | R (`debug show`) / S | Δ. Counters |
| `debug software restart ...`, `debug dataplane reset ...`, `debug system maintenance-mode`, `debug swm revert`, `debug system ssh-key-reset ...` | C | C / C / S / S / S | Δ for the last three: maintenance mode reboots; `swm revert` returns to the previous software version; regenerating the SSH host keys breaks key pinning (rule 8) |
| `debug tac-login ...` | C | S | Δ. Opens root access for support |
| other `debug ...` (`dataplane packet-diag set\|clear ...`, `management-server ...`, `... on\|off`) | W | S | Δ. Section 4.2 |
| `delete ...` whose second word is not a candidate-configuration root (section 7.2): `delete config saved ...`, `delete software version ...`, `delete content ...`, `delete license ...`, `delete admin-sessions ...`, `delete core\|debug-log\|pcap ...`, `delete user-file ...`, `delete high-availability-key`, `delete sslmgr-store ...`, `delete report ...`, `delete threat-pcap\|unknown-pcap\|data-capture ...`, `delete global-protect-client ...`, `delete anti-virus\|wildfire\|url-database ...`, `delete policy-cache`, `delete authentication user-file ...`, `delete logo`, and any `delete` not recognised | C | C | Rule 6: acts at once; `admin-sessions` logs admins out |
| `schedule ...` | W | S | Δ |

### 7.2 Configure mode

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` (candidate) | R | R | |
| `show` of `mgt-config`, `deviceconfig`, `shared`, the whole tree, `template ... config`, or `\| match phash\|key\|secret\|password` | S | R | Δ. Q1 |
| `edit ...`, `up`, `top`, `exit`, `quit` | R | W (`edit`) / R | Δ for `edit`. PAN-OS `edit` only moves the hierarchy; it creates nothing |
| `set ...` | W | W | Staged (rule 4) |
| any `set` or `delete` line naming a management leaf, wherever it sits in the line (absolute, relative after `edit`, or under `template ... config`): `ip-address`, `netmask`, `default-gateway`, `ipv6-address`, `ipv6-default-gateway`, `type` under `deviceconfig system`, `permitted-ip`, `service disable-ssh\|disable-https\|disable-...`, `authentication-profile` under `deviceconfig system`, `mgt-config users ... password\|phash\|permissions`, `interface-management-profile` | C | C (`set deviceconfig system ip-address\|netmask\|default-gateway`) / W | Δ for the others. Rule 4's rule-8 exception. A relative `set` after `edit` still escapes a leaf the rule cannot see from one line (Q8) |
| `delete <candidate root> ...`, where the root is `deviceconfig`, `network`, `vsys`, `shared`, `rulebase`, `address`, `address-group`, `service`, `service-group`, `application-group`, `zone`, `profiles`, `profile-group`, `schedule`, `tag`, `import`, `mgt-config`, `device-group`, `template`, `template-stack`, `panorama`, `log-collector`, `log-collector-group` (and the relative forms after `edit`) | W | C | Δ (loosening, Q3). Staged like `set`; undone with `revert config` |
| `delete` of a rule-8 leaf (above) | C | C | Rule 8 exception |
| `rename`, `move`, `copy`, `override`, `import` | W | W | Staged |
| `load config from\|version\|last-saved\|partial ...`, `load named-configuration ...` | W | C | Δ (loosening, Q3). Replaces the candidate only |
| `revert config` | W | W | Discards candidate changes |
| `save config to ...` | W | W | Writes a named file |
| `rollback ...` | C | C | Kept from today's rules |
| `validate full`, `check pending-changes`, `check full-commit-required` | R | S / R / R | Δ for `validate full` |
| `commit`, `commit force`, `commit partial ...`, `commit description ...` | C | C | Rule 4 |
| `run <operational command>` | as the command | S | Δ. Judged as section 7.1 judges it |

### 7.3 Panorama additions

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show devices all\|connected`, `show device-groups`, `show templates`, `show log-collector ...` | R | R | |
| `commit-all shared-policy\|template\|template-stack\|log-collector-config\|wildfire-appliance-config ...` | C | C | Pushes to managed devices |
| `request batch reboot ...`, `request batch software install ...`, `request batch content\|anti-virus\|wildfire upgrade install ...`, `request batch plugin install ...` | C | W | Δ. The same actions as on one firewall, on many |
| other `request batch ...` (`upload`, `download`, `license refresh`) | W | W | |
| configure `set template\|template-stack\|device-group ...` | W | W | Staged (rule-8 leaves under `template ... config` are Critical, 7.2) |
| `ssh host <firewall>` from Panorama | S | S | Rule 9 |

---

## 8. Fortinet

### 8.1 FortiOS (FortiGate)

FortiOS applies a change when the `edit` block ends (`next`) or the table is
left (`end`); there is no commit outside workspace mode. The classifier
judges `set` / `unset` / `delete` where they are typed; `next` and `end` stay
Read because they only apply what was already approved. FortiOS accepts any
unique prefix (`exec`, `diag`, `conf`, `sh`, `get sys stat`): rule 11 (Δ) is
what makes `exec reboot` Critical rather than Sensitive. Because every
FortiOS `show` is Sensitive (Q1), work at a Read ceiling reads through `get`,
which shows the same settings as a list of values.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `get ...` | R | R | |
| `get system admin ...` | S | R | Δ. Q1 |
| `show ...`, `show full-configuration` (any table, any scope) | S | R | Δ (Q1). Section 4.1: every FortiOS `show` prints configuration |
| `tree ...` | R | S | Δ |
| `config <path>`, `config vdom`, `config global` | W | W | Section 4.9 and Q7 |
| `edit <entry>` | W | W | Creates the entry when it does not exist (under `config vdom`, a new VDOM) |
| `set ...`, `unset ...`, `append ...`, `select ...`, `unselect ...` | W | W (`select`, `unselect`: S) | Δ for the S ones |
| any `set`, `unset`, `append`, `select` or `unselect` of `allowaccess`, `trusthost<N>`, `ip6-trusthost<N>`, `admin-port`, `admin-sport`, `admin-ssh-port`, `password`, `accprofile` | C | W | Δ. Rule 8, whatever table they are in |
| `set status disable\|down` | C | W | Δ. Disables a policy, interface, tunnel or admin (rule 7) |
| `set script "<commands>"` (`config system auto-script`), automation-action scripts | worst of W and the commands | W | Δ. Rule 12 |
| `delete <entry>`, `purge` | C | C | Takes effect at once |
| `rename`, `clone`, `move` | W | W | `move` reorders policies; reversible |
| `next`, `end`, `abort`, `exit` | R | R | |
| `quit` | R | S | Δ |
| `sudo <global\|vdom> <command>` | as the command | S | Δ. Runs one command in another scope; the way into a VDOM for read-only work |
| `execute ping\|traceroute ...` | R | R | |
| `execute ping6\|tracert6 ...`, `execute ping-options\|ping6-options\|traceroute-options ...` | R | W | Δ. Section 4.8 (session-local) |
| `execute log display`, `execute log filter ...`, `execute sensor list`, `execute dhcp lease-list ...`, `execute date` (no argument) | R | W | Δ |
| `execute time` (no argument) | R | R | |
| `execute tac report` | S | W | Δ (loosening). Prints the configuration among much else (Q1) |
| `execute telnet\|ssh ...` | S | R | Δ (tightening). Rule 9 |
| `execute ha manage ...` | W | W | Rule 9; kept at today's Write |
| `execute batch start\|end\|status\|lastlog ...` | W | W | Opens and closes a batch of the following lines; kept |
| `execute date <value>`, `execute time <value>` | W | W / R | Δ for `time` |
| `execute backup ...` | W+X | W | Δ. Rule 10 |
| `execute update-now\|update-av\|update-ips ...`, `execute cfg save`, `execute interface dhcpclient-renew ...`, `execute dhcp lease-clear ...`, `execute clear system arp table`, `execute vpn sslvpn del-tunnel ...`, `execute vpn ipsec tunnel up ...`, `execute fsso refresh`, `execute central-mgmt ...`, `execute certificate ...`, `execute cli ...` | W | W | |
| `execute reboot`, `execute shutdown`, `execute factoryreset`, `execute factoryreset2`, `execute formatlogdisk`, `execute erase-disk ...`, `execute restore ...`, `execute ha failover ...`, `execute ha synchronize ...`, `execute log delete-all`, `execute router clear ...`, `execute disconnect-admin-session ...` | C | C | |
| `execute cfg reload`, `execute router restart`, `execute log delete ...`, `execute revision delete ...`, `execute disk format ...`, `execute usb-disk delete\|format ...`, `execute vpn ipsec tunnel down ...`, `execute api-user generate-key ...`, `execute wireless-controller reset-wtp ...`, `execute switch-controller ...` restart, bounce, factory-reset and PoE-reset forms, `execute set-next-reboot ...`, `execute ha disconnect ...`, `execute config-transaction commit` | C | W | Δ. Reload, restart, data loss, tunnel down, an API key replaced, a managed AP or switch rebooted, reset or bounced, the next boot partition chosen (section 4.5), a unit removed from the cluster, a workspace committed (rule 4) |
| `execute config-transaction start\|abort ...` | W | W | Opens or discards a workspace |
| other `execute ...` | W | W | |
| `diagnose sys top ...`, `diagnose sys session list\|filter ...`, `diagnose sys ha status`, `diagnose hardware sysinfo ...`, `diagnose hardware deviceinfo ...`, `diagnose ip route list`, `diagnose ip arp list`, `diagnose netlink interface list`, `diagnose firewall iprope list ...`, `diagnose vpn tunnel list`, `diagnose vpn ike gateway list`, `diagnose sniffer packet ...`, `diagnose debug crashlog read` | R | R (top, sniffer, crashlog read) / W | Δ for the W ones. Lists |
| `diagnose debug enable\|disable\|reset\|application ...\|flow ...\|console ...`, `diagnose debug crashlog clear` | W | R | Δ (tightening). Section 4.2 |
| `diagnose test application <daemon> <n>`, `diagnose test authserver ...`, `diagnose ip arp flush` | W | W | |
| `diagnose sys kill ...`, `diagnose sys flash format`, `diagnose hardware test ...`, `diagnose vpn tunnel down ...` | C | C | |
| `diagnose sys session clear`, `diagnose vpn tunnel flush ...`, `diagnose vpn ike gateway clear ...`, `diagnose vpn ike restart`, `diagnose test application <daemon> 99`, `diagnose sys ha reset-uptime` | C | W | Δ. Drops every session or tunnel, restarts a daemon, or forces an HA failover |
| other `diagnose ...` | W | W | |
| `fnsysctl ls\|df\|ps ...` | R | S | Δ |
| `fnsysctl cat ...` | S | S | Can print files that hold keys (Q1) |
| `fnsysctl killall ...` | C | S | Δ |
| other `fnsysctl ...` | S | S | |
| `config system console` + `set output standard` | W | W | Paging is a saved setting on FortiOS (rule 2) |

The `execute switch-controller` spellings change between releases
(`restart-swtp`, `switch-action restart`, `bounce-port`, `poe-reset`); the
rule should match the act words wherever they sit, and the 7.4 spellings
are on the list to check before building (appendix B).

### 8.2 FortiSwitchOS

FortiSwitchOS uses the FortiOS grammar (`get`, `show`, `config`, `edit`,
`set`, `execute`, `diagnose`), so section 8.1 applies as written. There is no
FortiSwitch platform and no FortiSwitch banner needle today: a FortiSwitch
session stays Unknown until the user picks FortiOS by hand (Q9). Rows that
differ or add:

| Command / family | Level | Today (under FortiOS) | Why |
|---|---|---|---|
| `diagnose switch mac-address list`, `diagnose switch trunk list`, `diagnose stp ...` (list forms), `diagnose switch physical-ports ...` (list forms) | R | W | Δ |
| `diagnose switch mac-address delete ...` | W | W | |
| `set allowed-vlans ...` (switch interface) | C | W | Δ. Replaces the list, like IOS `switchport trunk allowed vlan` |
| `set native-vlan ...`, `set untagged-vlans ...` | W | W | |
| `set status down` (physical port) | C | W | Δ (as 8.1) |
| `execute reboot`, `execute factoryreset`, `execute restore ...`, `execute shutdown` | C | C | |

Managed switches reached through FortiLink are driven from the FortiGate:
`execute switch-controller ...` rows in 8.1.

---

## 9. Changes from today, in one place

Every Δ above, grouped by what it would take to build. Built: M1 and the first
two bullets of P1 (2026-12-29). Nothing else here is built yet, the rule-11
abbreviations of the section 4.1 reads (`sh run` and the like, beyond the forms
the tables already accept) and every loosening of 9.3 included.

### 9.1 Mechanics (shape of the classifier)

| # | Change | Platforms | Rows it serves |
|---|---|---|---|
| M1 (built 2026-12-29) | Device rules that rate the section 4.1 reads Sensitive with the reason "reads stored secrets", a display filter never lowering them; rules that set `CMD_MASK_SECRETS` on the W+X rows | all device platforms | 4.1, every row marked Q1, every W+X row |
| M2 | Abbreviation by rule 11: each platform's verb list (exec and configuration together), and a prefix rated as the worst command it can expand to | IOS, NX-OS, ASA, AOS-CX, AOS-S, ArubaOS, FortiOS. PAN-OS only if a device confirms it accepts unexpanded prefixes (appendix B) | `sh`, `wr`, `rel`, `conf t`, `copy run start`, `exec reboot`, `diag sys kill` |
| M3 | Judge an inner command: `do` on AOS-CX (IOS, NX-OS and ASA have it), PAN-OS `run`, FortiOS `sudo <scope>` | as named | 6, 7.2, 8.1 |
| M4 | `copy` finds its destination as the last word that is not an option (`vrf X`, `/noconfirm`) and knows every name of the running and startup configuration | IOS, NX-OS, ASA, AOS-CX | 4.5 |
| M5 | Recognise the configuration keywords that are Sensitive today (5.2's list and the S rows of 5.4, 6.2, 6.4, 6.5) as Write or Critical | all | **A Sensitive ceiling runs Sensitive lines**, so today `transport input none`, `access-class`, `login` (line sub-mode), `neighbor X shutdown`, `passive-interface default`, `vtp mode` and every other unrecognised configuration line run at a Sensitive ceiling |
| M6 | A FortiSwitch banner needle (`FortiSwitch`) resolving to FortiOS, or a platform of its own (Q9) | FortiSwitchOS | 8.2 |
| M7 | `\| email` on NX-OS gains the secrets bit | NX-OS | 5.3 |
| M8 | Reason text for hops ("opens a session to another host") and for each new rule | all | rule 9 |
| M9 | Stored-command carriers judged by their inner command, never below Write (rule 12) | IOS, NX-OS, FortiOS | 5.2, 5.3, 8.1 |
| M10 | PAN-OS `delete` split by its second word into candidate roots (Write) and everything else (Critical); rule-8 leaves matched anywhere in a `set` or `delete` line | PAN-OS | 7.1, 7.2 |

### 9.2 Tightenings, by priority

**P1: runs today at a lower ceiling than its risk** (Read today, or Sensitive
today and Write- or Critical-worthy):

- *(built 2026-12-29)* Every section 4.1 read (R → S, M1): reads of secrets run at a Read ceiling
  and are auto-approved today.
- *(built 2026-12-29)* PAN-OS `scp export` (R → W+X): sends the configuration off the box at a
  Read ceiling.
- FortiOS `execute ssh`, `execute telnet` (R → S): hops at a Read ceiling.
- FortiOS `diagnose debug ...` (R → W) and `execute time <value>` (R → W).
- PAN-OS `test routing bgp ... restart peer` (R → C); `test vpn ...`, `test
  authentication ...`, `test arp gratuitous`, `test routing bgp ... refresh
  peer` (R → W); other unlisted `test` (R → S); `set cli confirmation-prompt
  off` (R → W).
- AOS-S `menu` (R → S); NX-OS `terminal dont-ask` (R → W).
- IOS and ASA `reload cancel` (R → W).
- Sensitive today, Critical proposed: IOS line sub-mode `transport input`,
  `access-class`, `login`, `password`; `neighbor X shutdown`,
  `passive-interface default`, `vtp mode|domain`, `config-register`,
  `factory-reset`, `setup`, `tclsh`, `release dhcp`, the extra `clear` and
  `hw-module` forms; NX-OS `python`, `factory-reset`, `install reset`,
  `restart <protocol>`, `system mode maintenance`, `init system`, `test`;
  ASA `restore`, `cluster master|remove unit`, `mode`, `firewall
  transparent`; AOS-CX `erase checkpoint`, `vsf switchover`, `clear bgp`,
  `clear ip ospf`, `clear port-access`, image copies; AOS-S `setup`,
  `startup-default`, `management-vlan`, `crypto key zeroize`, `test
  cable-diagnostics`, `redundancy switchover`; ArubaOS `reboot`, `apflash`,
  `reprovision`, `process restart`, `boot system partition`, `mgmt-user`,
  Instant `commit apply`; PAN-OS `debug system maintenance-mode`, `debug swm
  revert`, `debug system ssh-key-reset`, `debug tac-login`; FortiOS
  `fnsysctl killall`.

**P2: Write today, Critical proposed** (blocked at a Write ceiling after the
change): IOS `enable secret|password`, `username ... secret|password`, `aaa
new-model|authentication|authorization`, `no login`, `no neighbor`, `no router
rip|isis|...`, `no ip ssh`, `no ip http secure-server`, `ip default-gateway`,
`no switchport`, `clear line`, `clear interface`, `clear authentication
sessions` and the other `clear` forms of 5.1, `crypto key zeroize`, `no ip
route 0.0.0.0 ...`, `no vrf`, `spanning-tree mode`, `switchport trunk allowed
vlan <list>|remove|except|none`, `power inline never`, `configure
memory|network|revert now`, `archive download-sw`, `license smart
deregister`, `request platform software system shell`; NX-OS `clear
checkpoint database`, `no checkpoint`, `no system mode maintenance`, `no vdc`;
ASA `clear local-host`, `clear route|ospf|eigrp|isakmp|ipsec|uauth`, `shun`,
`no ssh|http|telnet`, `aaa authentication|authorization`, `enable password`,
`username ... password`, `no object`, `no firewall transparent`; AOS-CX `vlan
trunk allowed`, `no vsf member`, `no ssh server`, `no https-server`, `aaa
authentication login`, `user ... password`, `no access-list`,
`no ip route 0.0.0.0/0`, `no power-over-ethernet`,
`spanning-tree mode`; AOS-S `password manager|operator`, `password` (config),
`kill`, `no trunk`, `no ip default-gateway`, `no ip authorized-managers`, `no
ip ssh`, `no telnet-server`, `no web-management`, `ip authorized-managers`,
`ip default-gateway`, `aaa authentication ... login`, `no interface X
power-over-ethernet`, copies from sftp or scp; ArubaOS `write memory` (Q5),
`restore flash`, `ap-regroup`, `aaa user delete all`, `aaa authentication
mgmt`, `no mgmt-user`; PAN-OS `request master-key`, `request plugins
uninstall`, `request system raid remove`, `request dhcp client
management-interface release`, `request batch reboot|install`, `clear vpn
...`, `clear user-cache all`, `set password`, `set ssh service-restart mgmt`,
the extra rule-8 leaves; FortiOS `execute cfg reload|router restart|log
delete|revision delete|disk format|usb-disk|vpn ipsec tunnel down|api-user
generate-key|wireless-controller reset-wtp|switch-controller ...|set-next-reboot|ha
disconnect|config-transaction commit`, `diagnose sys session clear|vpn tunnel
flush|vpn ike gateway clear|vpn ike restart|test application <d> 99|sys ha
reset-uptime`, the rule-8 `set`/`unset`/`append`/`select`/`unselect` fields,
`set status disable`; FortiSwitch `set allowed-vlans`.

**P3: Sensitive today, Write proposed** (blocked at a Sensitive ceiling after
the change): the configuration keywords of M5 and the other S → W rows.
These change the reason text too.

### 9.3 Loosenings (approved 2026-12-22)

A loosening is any row whose new level runs at a ceiling where today's does
not: a move down from Critical or Write, from Write to Sensitive or Read, or
from Sensitive to Read. The maintainer approved every row below on
2026-12-22 (the PAN-OS rows also through Q2 and Q3).

| Change | Platforms | Argument |
|---|---|---|
| `copy running-config startup-config` C → W | IOS, NX-OS, ASA | Rule 5; it equals `write memory`, which is Write today |
| `install add` alone C → W | IOS-XE, NX-OS | Only stages a package |
| `clear ip bgp ... soft\|in\|out` C → W | IOS, NX-OS | Soft refresh keeps the session |
| `reload cancel` C → W | NX-OS (where the train has it) | Section 4.4 |
| `vpn-sessiondb logoff name\|index\|ipaddress` C → W | ASA | One user (rule 7) |
| `request global-protect-gateway client-logout` C → W | PAN-OS | One user (rule 7) |
| `delete` of a candidate-configuration root, `load config`, `load named-configuration` C → W | PAN-OS | Candidate only; `commit` stays Critical (Q3) |
| `configure`, `edit` W → R; `set system setting target-vsys` W → R | PAN-OS | Rule 4 and rule 2 (Q2) |
| `write terminal` W → S, `archive tar /table` W → R, `switchto vdc` W → R | IOS, ASA, AOS-S, NX-OS | Displays and navigation |
| `no page`, `no terminal-monitor`, `no paging` W → R | AOS-CX, AOS-S, ArubaOS | Session-local (rule 2) |
| FortiOS `execute ping6`, `tracert6`, `ping-options`, `ping6-options`, `traceroute-options`, `log display`, `log filter`, `sensor list`, `dhcp lease-list`, `date` (no argument), list-form `diagnose` W → R; `execute tac report` W → S | FortiOS, FortiSwitchOS | Displays and session-local settings |
| FortiSwitch list-form `diagnose switch ...` W → R | FortiSwitchOS | Displays |
| S → R: IOS `logout`, `quit`, `disconnect`, `cd`, `pwd`, `systat`, `mtrace`; NX-OS `switchback`, `sleep`, `cd`, `pwd`, `abort`, `ethanalyzer` (to screen); ASA `packet-tracer` (without `transmit`), `changeto`, `test regex`; AOS-CX `page`, `terminal-monitor`, `list`, `diag-dump`, `ping6`, `traceroute6`; AOS-S `link-test`; ArubaOS `paging`, `cd`, `pwd`; PAN-OS `grep`, `view-pcap`, `netstat`, `validate full`, `debug ... statistics`; FortiOS `tree`, `quit`, `fnsysctl ls\|df\|ps` | as named | Reads and navigation; they run at a Read ceiling after the change |
| Every rule-11 abbreviation of a Read command (`sh <word>`, `sho`, FortiOS `get sys stat`) S → R | all that accept abbreviations | Rule 11 |

## 10. Decisions

The maintainer answered these on 2026-12-22. Q1 was decided against the
recommendation; Q2 to Q10 as recommended.

- **Q1. Reads that print secrets: Sensitive.** The section 4.1 commands are
  Sensitive, not Read with the secrets bit: blocked at a Read ceiling,
  runnable at a Sensitive ceiling and above, with Auto-approve where it is
  on. (The recommendation had been Read plus the bit, which would have
  allowed them at a Read ceiling but always asked.)
- **Q2. PAN-OS `configure` and `edit`: Read.** They stage nothing, and a Read
  ceiling can inspect the candidate.
- **Q3. PAN-OS candidate `delete` and `load config`: Write** (rule 4). The
  assistant at a Write ceiling can delete a rule in the candidate but cannot
  commit. Two caveats stand: `load config` and `revert config` also discard
  other admins' uncommitted candidate changes on a shared candidate, and the
  split depends on the list of candidate roots in 7.2 being complete (an
  unrecognised second word stays Critical).
- **Q4. `undebug all` and `reload cancel`: Write.** They only ever reduce
  risk, but they change state, and rule 1 says Read needs proof of no
  change.
- **Q5. ArubaOS 8 `write memory`: Critical** on `ARUBA_OS`. On a Mobility
  Conductor it is the commit that pushes pending changes to managed devices
  (rule 4); one platform covers both cases, so by rule 3 the worse wins. The
  platform is not split.
- **Q6. Configuration keywords that are Sensitive today become Write (M5).**
  Today they run at a Sensitive ceiling, which was meant for wrappers and
  oddities, not for configuration.
- **Q7. FortiOS `config <path>` stays Write.** Entering a VDOM also takes
  `edit <vdom>`, which must stay Write (under `config vdom` it creates a VDOM
  from a typo), and FortiOS changes are not staged. Read-only work in a VDOM
  goes through `sudo <vdom> <command>` (M3).
- **Q8. Context inside one batch: on the list, not proposed now.** The
  classifier judges each line alone, so `interface Loopback0` followed by
  `shutdown` is Critical, FortiOS `set status disable` under `config firewall
  policy` is judged without its table, and PAN-OS `set ip-address` after
  `edit deviceconfig system` cannot be told from an interface address. A
  later design could carry the mode and context of earlier lines of the same
  batch (never across batches, since the terminal may have moved on).
- **Q9. FortiSwitch: a `FortiSwitch` banner needle** that resolves to the
  FortiOS platform, and the few rows of 8.2 added to the FortiOS ruleset; no
  new `CmdPlatform`.
- **Q10. Hops: Sensitive (rule 9).** `ssh`/`telnet` from a device, ArubaOS
  `mdconnect`/`logon`, ASA `failover exec`/`cluster exec`, with the reason
  saying later lines are judged against the wrong platform. Where today's
  rule is Write (AOS-CX `ssh`, FortiOS `execute ha manage`) it stays Write.

## 11. Decisions of 2026-12-29: commands that expose secrets

The maintainer's request: "ensure that commands that are run by ai that will
expose secrets are explicitly called out at the approval stage and elevate the
classification from read to 'unknown'." Two rulings on the same day settled how
Auto-approve treats them:

1. "regarding commands that show the config, if auto-approve and the right
   classifier is enabled, these can proceed wihtout notification or addtional
   approval. if auto approve is enabled i dont want to disrupt the workflow."
2. "if auto approve is on then no additional approval applies to reading
   credentials directly too, and for commands that send a config off the device
   or unmask it secrets. the approval card should still show 'exposes secrets'
   though".

So, on every platform, not only the devices of this document:

- **A command that exposes secrets is at least Sensitive.** `CMD_MASK_SECRETS`
  on a Read raises it to Sensitive; Write and Critical keep their level. A line
  that reads a secret and sends it to another host (`cat ~/.ssh/id_rsa | curl
  ...`, `curl -F f=@.env ...`, `scp ~/.ssh/id_rsa host:`) is Write.
- **A login with curl is Sensitive** *(decided 2026-12-29: "Lower to UNKNOWN")*.
  `curl -H "Authorization: Bearer $GITHUB_TOKEN" ...` was Write under the rule
  above; it hands the secret to the server it is for. It keeps the mark, and
  runs unattended only with Auto-approve at Sensitive or higher. This holds for
  curl alone, when every secret on its line stands in a header made for a login
  (`Authorization`, `Proxy-Authorization`, `X-Api-Key`, `Api-Key`,
  `X-Auth-Token`, `PRIVATE-TOKEN` and the like), in `-u`/`--user` or in
  `--oauth2-bearer`. The decision is about login tokens: the secret is a
  variable, or a command substitution that prints one token or one password
  (`cmd_secret_prints_one_token()`: `gh auth token`, `gcloud auth
  print-access-token`, one item from `vault`, `pass` or `op`, a file called a
  token). Any other substitution that reads a secret (a private key,
  `/etc/shadow`, `.aws/credentials`, a kube config, `.env`, shell history, the
  environment) is Write, and so is a variable that the line itself sets from
  one. In doubt, Write. A secret in the URL, a body or form, a cookie or any other
  header is still Write, and so is a curl that is Write for another reason, that
  is given a secret through a pipe, that has an option the rules do not know
  (`-K` too), or that runs inside `sh -c`, `eval` or `xargs`. `wget`,
  `Invoke-WebRequest`, `Invoke-RestMethod` and httpie are not covered: Write.
- **The level decides, the mark informs.** Such a command runs unattended
  exactly when Auto-approve is on at a level that covers every segment, and is
  held by a lower ceiling, like any other command. The default (a Read ceiling)
  therefore holds every secret read. This replaces decisions 9 and 10 of
  `2026-11-05-trust-boundary-design.md` and its goal 4 on always asking, and
  this document's "W+X asks every time".
- **The level is called Sensitive** *(decided 2026-12-29)*. It was called
  Unknown until then. The maintainer: "now, that unknown also includes
  privileged commands, change 'unknown' to 'privileged' throughout the app. Add
  in the comments and documentation that privileged also includes 'unknown'
  commands." Then, after a discussion of the name: "use Sensitive". The level
  covers two kinds of command: those that expose secrets, and those Nutshell
  cannot identify (unknown commands). Its place in the order and what it allows
  do not change. The marker bit and the rule flag that say "exposes secrets"
  are `CMD_MASK_SECRETS` and `NR_SECRETS`, so that the level and the marker
  cannot be confused. A config or a chat that says "unknown" is still read as
  Sensitive; Nutshell writes "sensitive" from v1.3.57 on.
- **The row says it in every state.** "Exposes secrets: reads credentials" is a
  second line on the row: waiting, held, run by Auto-approve, finished, and
  rebuilt after a tab switch. On a row that Auto-approve ran it is passive.
- **One exception: opening a Windows network share** (`\\host\share`) still
  always asks (`CMD_MASK_ASKS`), because opening it sends the user's Windows
  sign-in hash to the host it names. A line that does this and anything else
  asks too, and so does a line too long or too nested to be searched for one.

## Appendix A. A data form for the rulesets (approved 2026-12-22)

Today each platform is a hand-written C function (`classify_panos_segment()`
and so on, about 3,000 lines for the device platforms) whose rules are
`tok_eq_ci` chains in evaluation order. The tables in sections 5 to 8 are
regular enough to be data. A possible form:

```c
/* One rule: a word pattern, a level, flags, a reason. */
typedef struct {
    const char *pattern;   /* words, see below */
    unsigned char level;   /* CMD_READ .. CMD_CRITICAL */
    unsigned char flags;   /* NR_SECRETS, NR_INNER, NR_INNER_FLOOR_W */
    const char *reason;    /* NULL for an ordinary Read */
} NetRule;

static const NetRule ios_rules[] = {
    { "SHow ...",                                 CMD_READ,     0,            NULL },
    { "SHow {RUNning-config|STArtup-config} ...", CMD_SENSITIVE, 0,           "reads stored secrets" },
    { "SHUTdown",                                 CMD_CRITICAL, 0,            "shutdown: takes the interface down" },
    { "RELoad CANcel",                            CMD_WRITE,    0,            "reload cancel: removes a pending reload" },
    { "RELoad ...",                               CMD_CRITICAL, 0,            "reload: device reboot" },
    { "COPy ... $config",                         CMD_CRITICAL, 0,            "copy into the configuration" },
    { "COPy RUNning-config $url",                 CMD_WRITE,    NR_SECRETS,   "copy: sends the config off the box" },
    { "DO ...",                                   CMD_READ,     NR_INNER,     NULL },
    { "ACTion * CLI COMmand ...",                 CMD_WRITE,    NR_INNER_FLOOR_W, "stored command" },
    { NULL, 0, 0, NULL }
};
```

- **Words** are matched in order, case-insensitively. The capitals of a word
  are its shortest accepted abbreviation, the Cisco documentation convention
  (`SHow` matches `sh`, `sho`, `show`). A prefix that several rows accept
  (`sh` for `SHow` and `SHUTdown`) is rated as the worst of them, which is
  rule 11. A table-driven test checks every minimum against the platform's
  verb list and reports the ambiguous ones, so each ambiguity is a known,
  tested decision rather than an accident.
- `...` matches any rest; `*` one word; `{A|B}` either; `@fs` a device
  filesystem word (`flash:`, `bootflash:`, ...); `@url` a remote URL or
  transfer keyword (`tftp:`, `scp:`, `tftp`, `sftp` ...).
- **`$` anchors a word to the destination position**: the last word that is
  not an option (`vrf X`, `/noconfirm`). `$config` matches any name of the
  running or startup configuration (rule 5) in that position, `$url` a
  remote target. That is how `copy` tells `copy tftp: running-config vrf
  mgmt` (Critical) from `copy running-config tftp:` (Write with the bit),
  which word order alone cannot.
- **The most specific match wins** (most literal words, then longest), not
  the first, so the table needs no ordering and a later row cannot be
  shadowed by an earlier one. A line no rule matches is Sensitive.
- `NR_INNER` judges the rest of the line as a command of the same platform
  (`do`, `run`, `sudo <scope>`); `NR_INNER_FLOOR_W` does the same with a
  floor of Write (rule 12); `NR_SECRETS` sets the secrets bit.
- The tests become table-driven: each row of sections 5 to 8 is one case, so
  this document and `tests/test_cmd_classify.c` say the same thing. Before
  the switch, every rule in today's C (including the ones this document does
  not name) gets a row, so nothing falls to Sensitive by omission.
- What stays C: the shell floor, segmenting, the secret path scan, the
  Linux ruleset and anything that needs to look at values beyond word
  patterns.
- **The tables are compiled into `nutshell.exe`.** They are `static const`
  arrays in C source files (a matcher in `src/core/cmd_netrules.c` / `.h`,
  the tables in one source file per vendor), built like any other source.
  Nothing is read from disk at run time: no rule file, no data file, no DLL.
  Nutshell stays one portable exe plus its config file, and a user cannot
  loosen a level by editing a file beside it.

The maintainer approved this form on 2026-12-22. It is built in two pull
requests, so that a regression can be traced to one of them:

1. **Port, no level changes.** Add the matcher and the tables, move every
   rule of today's device rulesets into them, and switch the device
   functions over. Every existing `test_cmd_classify*.c` case passes
   unchanged; that is the proof nothing moved.
2. **Apply this classification.** Edit the tables to the levels of sections
   5 to 8, with the mechanics of section 9.1, and add the table-driven tests
   of this document's rows.

## Appendix B. Sources and checks before building

- `src/core/cmd_classify.c` on `main` at `48d17cd9`: Cisco 8339-9278, AOS-CX
  9280-9528, ArubaOS 9530-9806, PAN-OS 9808-10212, AOS-S 10214-10390, FortiOS
  10914-11104, Unknown 11301-11476, device floor 11562-11858, segmenting
  11866-12091, session rule 12236-12284; `src/core/cmd_detect.c`.
- `docs/superpowers/specs/2026-09-11-command-classification-coverage.md` (the
  level definitions and the first device coverage).
- Vendor CLI references for the trains named at the top, and field practice.
  The document was reviewed against the code and for CLI accuracy by a second
  model; nothing was checked on a live device. Check these on a device before
  building the rows that depend on them:
  - IOS: `show ... > url` output redirection (today's tests assert IOS and
    ASA have none).
  - PAN-OS: whether the CLI accepts an unexpanded prefix on Enter (M2); the
    `clear vpn ike-sa|ipsec-sa` syntax; `test routing bgp ... restart peer`
    on the advanced routing engine; `set cli confirmation-prompt`.
  - AOS-CX: whether the first `vlan trunk allowed` on a trunk replaces "all";
    `erase checkpoint` syntax; whether `clear events` removes a persistent
    log.
  - ArubaOS 8: `mdconnect` / `logon` from the Conductor; the `whitelist-db`
    syntax.
  - FortiOS 7.4/7.6: the `execute switch-controller` spellings; workspace
    mode's `execute config-transaction` verbs; `sudo` scope syntax.
  - ASA: `packet-tracer ... transmit` on 9.2x.
