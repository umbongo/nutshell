# Network CLI command classification: Palo Alto, Cisco, Aruba, Fortinet

**Date**: 2026-12-21
**Status**: DRAFT for the maintainer's review. Nothing is built: no classifier
code changes until the classification below is approved (CLAUDE.md: a new
design needs approval before it is built).
**Subject**: `src/core/cmd_classify.c` / `.h`, `src/core/cmd_policy.c`, the
AI panel's Read / Unknown / Write / Critical strip.
**Covers**: Palo Alto PAN-OS and Panorama; Cisco IOS / IOS-XE, NX-OS and ASA;
Aruba AOS-CX, AOS-S (ProCurve / ProVision) and ArubaOS 8 controllers,
Mobility Conductor and Instant; Fortinet FortiOS (FortiGate) and FortiSwitchOS.

How to read this document: section 1 says what the four levels mean in the
code today. Section 2 says how the classifier sees a network CLI. Section 3
gives the rules used to place every command, and section 4 settles the edge
cases once for all vendors. Sections 5 to 8 are the per-vendor reference,
grouped by OS family and by mode. Section 9 lists every change from today's
behaviour in one place, section 10 the questions only the maintainer can
answer, and appendix A a draft of a data form for the rulesets.

In the tables:

- **R**, **U**, **W**, **C** are Read, Unknown, Write and Critical.
- **R+S** is Read with the sensitive bit (`CMD_MASK_SENSITIVE`): the command
  only reads, but what it prints holds credentials, keys or hashes, so it
  asks every time, even at Critical with Auto-approve on
  (`cmd_policy_runs_unattended()`). **W+S** is the same on a Write.
- **Today** is what `cmd_classify()` returns on `main` at `48d17cd9`
  (v1.3.32) for that platform, read from the code by three surveys.
  **Δ** marks a row where the proposal differs from today.
- "Any args" means the level does not depend on what follows the verb.

"All the commands" is taken as every top-level verb of each mode, plus every
subcommand whose level differs from its verb's. Listing every leaf of every
command tree would run to thousands of rows that all inherit their verb's
level; the tables name a subcommand only where it changes the answer. Verb
lists are from current trains (PAN-OS 11.x, IOS-XE 17.x, NX-OS 10.x,
ASA 9.2x, AOS-CX 10.1x, AOS-S 16.1x, ArubaOS 8.1x, FortiOS 7.4/7.6,
FortiSwitchOS 7.4); older trains have fewer verbs, not different meanings.

---

## 1. What the levels mean today

From `cmd_classify.h`, `cmd_policy.h` and the strip's tooltips
(`k_cell_tips`, `cmd_policy.c`):

| Level | Code meaning | Tooltip | Gate |
|---|---|---|---|
| Read (0) | "Provably read-only: matched an explicit read rule" | commands that only inspect | Runs at every ceiling |
| Unknown (1) | "No rule claimed it -- could be anything. Gated like a write" | commands the classifier cannot place, including wrappers that hide what they run | Blocked at a Read ceiling |
| Write (2) | "Modifies state" | commands that change files or state | Blocked at Read and Unknown |
| Critical (3) | "Can cause outage/data loss" | commands that can destroy data or the system | Blocked below Critical; the card warns |

The dividing line the 2026-09-11 coverage spec set, and which this document
keeps: **Critical is "a careful engineer would schedule this"**: it drops
traffic, reboots, erases configuration or files, removes an object other
things depend on, or can lock the operator out. **Write is "reversible with
another command"**. **Read changes nothing**. **Unknown is not a level of
risk but an absence of knowledge**: it is the honest answer whenever the
classifier cannot see what will run.

Two more facts shape the network rows:

- A pipeline or `;`/`&&` chain takes the worst level of its segments, and the
  Auto-approve gate tests the whole set (`cmd_classify_mask()`).
- The sensitive bit is not a level. It marks a read of secrets so that it is
  never auto-approved. Today the command rules that set it (`printenv`,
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
- **Default.** An unmatched command is **Unknown** on every device platform
  ("unrecognised IOS command: X" and so on).
- **Abbreviations.** Only `conf t` and `debug`/`undebug` (IOS family) are
  matched as abbreviations. `show` matches any word that *starts with* `show`,
  so `sh run` is Unknown and `showfoo` is Read. Every other verb must be
  spelled in full: `wr`, `rel`, `copy run start`, `sh ip int br` are Unknown
  or Write, never the level the full spelling gets.
- **Platforms.** `CmdPlatform` has `CISCO_IOS`, `CISCO_NXOS`, `CISCO_ASA`,
  `ARUBA_CX`, `ARUBA_OS`, `HP_PROCURVE` (AOS-S), `PANOS` and `FORTIOS`, plus
  Comware, Junos, VyOS and MikroTik. There is no FortiSwitch platform. NX-OS
  and ASA run their own table and then fall through to IOS's.
- **`show` is Read with any arguments on every vendor**, including the ones
  that print secrets (section 4.1).

## 3. Placement rules

These decide every row in sections 5 to 8. Where a row looks surprising, one
of these is why.

1. **Read needs proof.** A command is Read only when every form of it reads.
   A verb with a mixed subtree (PAN-OS `debug`, FortiOS `diagnose`, `test`)
   is Write or Unknown by default, with its read-only subcommands named as
   Read.
2. **Session-local is Read.** Paging, terminal width, output format, the
   CLI's own pager and context navigation (`terminal length 0`,
   `set cli pager off`, `no page`, `changeto context`, `cd /md`, PAN-OS
   `edit` and `up`) change nothing on the device and nothing another user
   sees. A setting that looks session-local but is saved in the device's
   configuration is Write: FortiOS `config system console` / `set output
   standard`, ASA `pager` in config mode.
3. **The line is judged as written, not by its context**, because the
   classifier has no mode (section 2). A config-mode line is placed by what
   it does in the worst context it can appear in: `shutdown` is Critical
   because it may be the uplink. Section 10 Q8 proposes batch-level context
   as a later improvement.
4. **Staged changes are Write; applying them is Critical.** Where the OS has
   a candidate configuration (PAN-OS and Panorama, NX-OS `configure session`,
   ArubaOS Mobility Conductor pending changes, Instant `commit apply`,
   IOS-XE `configure revert`), editing the candidate is Write: it is undone
   with `revert`. The commit is Critical: it is the moment the change reaches
   traffic, it is not undone by one command, and it gives the maintainer the
   posture "the assistant may prepare, I commit" at a Write ceiling.
   Where changes apply at once (IOS, AOS-CX, AOS-S, FortiOS), the line itself
   carries the risk. One exception: a staged line that rule 8 covers (the
   management address, permitted IPs, admin accounts) is Critical where it is
   typed, as PAN-OS `set deviceconfig system ip-address` is today. The
   commit's card says only "commit", so the staged line is the one place the
   user can see the lock-out risk.
5. **Saving the running configuration is Write; replacing or erasing a saved
   or running configuration is Critical.** `write memory` and
   `copy running-config startup-config` are Write: they make the running
   state permanent, and the previous startup file is one `copy` away from
   being written again only if it was backed up, but the running state is
   unchanged. Copying anything *into* `running-config` or `startup-config`,
   `configure replace`, rollback, `write erase` and `erase startup-config`
   are Critical.
6. **Removing a file from the device is Critical; adding one is Write.** A
   deleted image or backup cannot be recovered on the box. Writing a file
   (`copy tftp: flash:`) is Write, unless it targets the boot image slot or
   the configuration (rule 5).
7. **Anything that reboots, fails over, restarts a process, drops every
   session, VPN tunnel, routing adjacency or NAT entry, or takes a port down
   is Critical.** Clearing counters, logs held in RAM, a single ARP or MAC
   entry, or one session is Write.
8. **Anything that changes how the operator gets in is Critical**:
   management ACLs and trusted hosts, `line vty`, admin accounts' removal or
   password, AAA method lists, management interface addresses, the SSH host
   key's removal, management ports.
9. **Leaving the device is Unknown.** `ssh`, `telnet`, `connect`, FortiOS
   `execute ssh`, Panorama `ssh host`, ArubaOS `logon`, FortiOS
   `execute ha manage` and NX-OS `attach module` hand the session to another
   CLI. The classifier keeps judging later lines against the first device's
   platform, so it cannot vouch for them. The same holds for opening a shell
   or interpreter on the device (`run bash`, `start-shell`, `tclsh`,
   `guestshell`, `python`, `fnsysctl`-less shells): Unknown at least, and
   Critical where the shell is root (NX-OS `run bash sudo`, AOS-CX
   `start-shell` is already Critical).
10. **Sending configuration or files off the box is Write with the sensitive
    bit**: `copy running-config tftp:`, `scp export configuration`,
    `execute backup config`, `| redirect tftp:`. It changes nothing on the
    device but copies its secrets to another host.
11. **An abbreviation takes the worst level among the verbs it can expand to
    on that platform** (Δ, all vendors). `sh` is Read on IOS because only
    `show` starts with `sh` in privileged exec; `rel` is Critical because it
    can only be `reload` or `release`, and the worse wins. A prefix the
    classifier cannot resolve against its verb list stays Unknown. The verb
    lists in sections 5 to 8 are what this needs.

## 4. Cross-vendor edge cases

### 4.1 `show` commands that reveal secrets

Every vendor prints at least hashed passwords, and often reversible or
plain-text keys, in its configuration displays. Proposal (Δ everywhere): these
stay **Read** (they change nothing, so a Read ceiling still allows them) but
carry the **sensitive bit**, so they are never auto-approved and the card says
why ("reads stored secrets"). A `| include` / `| grep` / `| match` filter does
not clear the bit: `show run | include secret` is the most direct way to read
one.

| Vendor | Commands that get the sensitive bit | What they expose |
|---|---|---|
| IOS / IOS-XE | `show running-config`, `show startup-config`, `show archive config ...`, `show configuration`, `more system:running-config`, `more nvram:startup-config`, `more` of any `.cfg` file, `write terminal`, `show tech-support` (it embeds the running config), `show crypto isakmp key`, `show crypto keyring`, `show key chain`, `show snmp community`, `show snmp user`, `show aaa servers` (keys on some trains) | Type 7 (reversible), 5/8/9 hashes, IKE pre-shared keys and key-chain strings in clear, SNMP communities in clear |
| NX-OS | `show running-config`, `show startup-config`, `show tech-support`, `show snmp community`, `show snmp user`, `show tacacs-server`, `show radius-server` (with `key`), `show key chain` | Type 5/8 hashes, type 7 keys, SNMP communities |
| ASA | `more system:running-config` (keys **unmasked**), `show running-config` (keys masked, password hashes shown), `show startup-config`, `write terminal`, `show tech-support`, `show crypto ...` key displays, `show running-config all tunnel-group` | Pre-shared keys in clear (via `more`), hashes |
| PAN-OS / Panorama | `show config running` / `candidate` / `pushed-shared-policy` / `pushed-template` / `merged`, `show config saved <file>`, configure-mode `show` of `mgt-config`, `deviceconfig`, `shared` or the whole tree, `show user ...` credential views, `show system state` | `phash` password hashes, master-key-encrypted secrets (`-AQ==...`), API keys' hashes, RADIUS/LDAP bind secrets |
| FortiOS / FortiSwitchOS | `show` (whole tree), `show full-configuration`, `show` of `system admin`, `user local`, `vpn ipsec phase1-interface`, `system ha`, `system snmp community`, `user radius`, `user ldap`, `system api-user`, `get system admin`; `execute backup` (W+S) | `ENC` values (reversible on older builds), admin password hashes |
| AOS-CX | `show running-config [all]`, `show startup-config`, `show checkpoint <name>`, `show tech`, `show snmp community`, `show running-config ...` of `aaa`, `radius-server`, `tacacs-server` | Ciphertext secrets (reversible with the export key), SNMP communities in clear |
| AOS-S | `show running-config`, `show config`, `show config <file>`, `show tech`, `show snmp-server` (communities), `write terminal` | Plain-text secrets when `include-credentials` is set, hashes otherwise |
| ArubaOS 8 | `show running-config`, `show configuration effective ...`, `show configuration committed ...`, `show tech-support`, `show mgmt-user`, `show local-userdb`, and every `show` after `encrypt disable` | Secrets masked as `******` unless `encrypt disable` is on (then clear), hashes |

`encrypt disable` (ArubaOS) is itself **W+S** (Δ): it turns on the display of
every secret in clear for the session.

### 4.2 `debug`

| Form | Level | Why |
|---|---|---|
| Cisco `debug ...` | C (today, kept) | Debugs on a busy router or switch can saturate the CPU and the console; `debug all` is the textbook outage |
| Cisco `undebug all`, `no debug all`, `u all` | W (today W), Δ for `u all` abbreviation | Changes state, but only ever reduces load. Kept at Write for consistency; see Q4 |
| PAN-OS `debug ...` | W by default, read-only subtrees R, restarts C | The tree mixes counters (`debug dataplane pool statistics`), settings (`debug ... on/set`) and restarts (`debug software restart`) |
| FortiOS `diagnose debug ...` | W | `diagnose debug enable` / `application X -1` / `flow` load the CPU and change console output |
| AOS-CX `debug ...` | W (Δ, today U) | Debug logging to buffer is light; a CPU-heavy destination is still only Write |
| AOS-S `debug ...` | W (Δ, today U) | Same |
| ArubaOS `debug`-style `logging level debugging ...` | W | Config change |

### 4.3 `clear`

`clear` is the verb that most often hides an outage. The split, the same for
every vendor:

| Critical (drops traffic, sessions or adjacencies) | Write (loses only counters, caches that relearn silently, or RAM logs) |
|---|---|
| BGP/OSPF/EIGRP/IS-IS neighbours or processes (except `soft`), the routing table, NAT translations, connections, crypto/VPN SAs, `clear line`, ASA `clear configure`, `clear xlate`, `clear conn`, `clear local-host`, PAN-OS `clear session all`, `clear log`, `clear user-cache all`, FortiOS `diagnose sys session clear`, `execute log delete`, ArubaOS `clear ap`, `aaa user delete all` | counters, statistics, ARP and MAC entries, `clear logging` (RAM buffer), access-list counters, DHCP bindings, a single PAN-OS session, `clear ip bgp ... soft` |

### 4.4 Reboot, restart and failover

Critical everywhere, including scheduled forms (`reload in 10`,
`reload at`): the schedule is a reboot the assistant arranged. Cancelling one
(`reload cancel`, FortiOS `execute set-next-reboot` reverting) is Write (Δ:
today Read on IOS/ASA, Critical on NX-OS and AOS-S). It changes state (a
pending reboot is a state), but only towards safety. HA actions
(`failover active`, `request high-availability state suspend`,
`execute ha failover set`, `redundancy force-switchover`, `vsf switchover`,
`system switchover`) are Critical.

### 4.5 Commit, save, copy

- **Commit** (PAN-OS `commit`, Panorama `commit-all`/push, NX-OS session
  `commit`, Instant `commit apply`, Mobility Conductor `write memory` that
  pushes): **C** (rule 4). `commit validate` / `validate full` /
  `configure session ... verify` / `check pending-changes`: **R**.
- **Save** (`write memory`, `copy running-config startup-config`,
  `copy run start`, `wr`, `save config`): **W** (Δ for IOS/NX-OS/ASA
  `copy running-config startup-config`, which is Critical today while
  `write memory`, its equivalent, is Write).
- **Copy into the running or startup configuration** from anywhere other
  than the running config: **C**, whatever trails the destination
  (`vrf mgmt`, `/noconfirm`) (Δ: today only the last token counts).
- **Copy out of the box** (tftp, scp, ftp, sftp, http, usb): **W+S** for a
  configuration, **W** for other files.
- **Copy into a file on the box**: **W**. Into a boot image slot
  (`primary`, `secondary`, `system: partition N`) or anything else that
  decides what the next boot runs (`boot system`, `boot set-default`,
  `startup-default`, `config-register`): **C**. A wrong image or boot
  setting is found at the next reload, when the device does not come back;
  today's IOS, NX-OS, ASA, AOS-S and ArubaOS rules already rate these
  Critical, and this keeps them so on every vendor. A line cannot tell
  whether the slot it writes is the one that boots next.

### 4.6 `delete`, `erase`, `format`, `squeeze`

Critical, with or without a device filesystem prefix (Δ: today `delete foo`
without `flash:` is Unknown on Cisco). In configuration (FortiOS `delete`,
`purge`; Cisco `no <object>` for dependency-carrying objects) see each
vendor. PAN-OS configure-mode `delete` edits only the candidate and is **W**
(rule 4).

### 4.7 `test`

`test` means different things per vendor, so it is per vendor:

- **PAN-OS** `test security-policy-match`, `nat-policy-match`,
  `pbf-policy-match`, `decryption-policy-match`, `qos-policy-match`,
  `dos-policy-match`, `routing fib-lookup`, `url`, `url-info-cloud`,
  `user-id`, `arp`, `data-filtering`: **R** (lookups). `test vpn ike-sa`,
  `test vpn ipsec-sa` (start negotiation), `test authentication`
  (sends credentials; failures can lock an account), `test
  scp-server-connection`, `test ... server-profile`: **W**.
- **Cisco** `test aaa group ...`, ASA `test aaa-server`: **W** (sends
  credentials). `test cable-diagnostics tdr`: **C** (takes the link down
  while it runs). `test crash` and every other `test` (hardware and platform
  diagnostics): **C**.
- **FortiOS** `diagnose test application <daemon> <n>`: **W**; the `99`
  form (restart the daemon) and `diagnose test application ... kill`
  variants: **C**. `diagnose test authserver`: **W**.
- **AOS-S** `test cable-diagnostics`, `virtual-cable-test`: **C**.
- **ASA** `packet-tracer` (a simulated packet, no traffic): **R** (Δ: Unknown
  today). PAN-OS `test` lookups are its equivalent.

### 4.8 `ping`, `traceroute` and friends

**R** on every vendor, with any arguments, including VRF/source/repeat/size
options and FortiOS `execute ping-options` / `execute traceroute-options`
(session-local, rule 2). They send probes but change no state. A very large
`repeat` count is a duration problem, not a state change. The same holds for
PAN-OS `ping`/`traceroute`, FortiOS `execute ping`/`ping6`/`traceroute`/
`tracert6`, AOS-S `link-test`, NX-OS `ping multicast`, Cisco `mtrace`.

### 4.9 Entering configuration mode

**W** (today W on IOS, NX-OS, ASA, AOS-CX, AOS-S, ArubaOS; kept). Entering
the mode changes nothing by itself, but it is the assistant declaring that
every following line is a change, and lines that would be harmless reads in
exec (`ip ...`, `interface ...`) are changes there. At a Read or Unknown
ceiling the user sees the intent blocked once, at its start. Leaving
(`end`, `exit`, `Ctrl-Z`, FortiOS `end` / `next`, PAN-OS `exit`/`quit`):
**R**. Note that FortiOS `next` and `end` *apply* the pending `set` lines;
those `set` lines were already judged Write, so applying is not judged again
(section 8.1).

PAN-OS `configure` is the exception: it enters the candidate, and every
change there is staged (rule 4), so `configure` is **R** (Δ, Q2).

---

## 5. Cisco

All three Cisco rulesets share one table: NX-OS and ASA rate their own verbs
first and fall through to IOS's. An unmatched line is Unknown.

### 5.1 IOS and IOS-XE: privileged exec (`#`)

User exec (`>`) is a subset: the same rows apply.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | Reads. Abbreviated `sh`, `sho` (Δ, today U) by rule 11 |
| `show` of the section 4.1 list, `more system:running-config`, `more nvram:startup-config`, `more <file>.cfg` | R+S | R | Δ. Prints hashes, type 7 passwords, IKE keys, key-chain strings, SNMP communities |
| `write terminal` | R+S | W | Δ. A display of the running config; today it shares `write memory`'s Write |
| `ping`, `traceroute`, `traceroute mac` | R | R | Section 4.8 |
| `mtrace` | R | U | Δ. Multicast traceroute |
| `terminal length / width / monitor / no monitor / exec ...` | R | R | Session-local (rule 2) |
| `enable` (bare or `enable 15`), `disable`, `exit`, `end`, `logout`, `quit`, `lock` | R | R (`logout`, `quit`, `lock`: U) | Δ for the last three. Mode change or leaving |
| `dir`, `pwd`, `cd`, `more <file>`, `verify`, `where`, `who`, `systat` | R | R (`pwd`, `cd`, `systat`: U) | Δ for the U ones. File and line listings |
| `disconnect` | R | U | Δ. Closes one of this line's own outgoing sessions |
| `telnet`, `ssh`, `connect`, `rlogin`, `resume` | U | U | Rule 9. Reason text to say "opens a session to another host" |
| `send` (message to other lines) | W | U | Δ. Writes to other users' terminals |
| `setup` | C | U | Δ. Interactive wizard that ends by replacing the configuration |
| `tclsh`, `event manager run`, `guestshell run ...` | U | U / W (`event`) / U | Rule 9: an interpreter or a script the classifier cannot see. `event manager run` Δ from W |
| `guestshell enable` / `disable` / `destroy` | W / W / C | U | Δ. Destroy removes the container and its files |
| `configure terminal` (and every abbreviation down to `conf t`) | W | W | Section 4.9 |
| `configure confirm`, `configure revert timer ...` | W | W | Confirms or re-arms a pending rollback |
| `configure replace ...`, `configure revert now`, `configure memory`, `configure network`, `configure overwrite-network` | C | C / W / W / W / W | Δ for all but `replace`. Each merges or replaces the running config from a file |
| `write`, `write memory`, `wr`, `copy running-config startup-config`, `copy run start` | W | W / W / U / C / W | Δ. Rule 5: saving. Today `copy running-config startup-config` is Critical, its abbreviation Write and `write memory` Write |
| `write network`, `copy running-config\|startup-config <tftp:\|scp:\|ftp:\|http:\|...>` | W+S | W | Δ. Rule 10: sends the config off the box |
| `write erase`, `erase startup-config`, `erase nvram:`, `erase <fs>:` | C | C | Rule 5 |
| `write core` | C | C | Forces a core dump; CPU and memory stall |
| `copy <anything> running-config` / `startup-config` (any trailing `vrf X`, `/noconfirm`) | C | C (only when the destination is the last word) | Δ for the trailing-word forms. Rule 5 |
| `copy <url> <fs>:<file>`, `copy <fs>: <fs>:` | W | W | Rule 6: adds a file |
| `delete`, `rmdir`, `format`, `squeeze` (with or without a filesystem prefix) | C | C with a prefix, U without | Δ for the no-prefix form. Rule 6 |
| `mkdir`, `rename` | W | U | Δ |
| `fsck` | W | U | Δ. Can repair, so it writes |
| `archive config` / `archive tar /create` | W | W | Writes an archive file |
| `archive tar /table` | R | W | Δ. Lists an archive |
| `archive tar /xtract` | W | W | Extracts files |
| `archive download-sw ...` | C | W | Δ. Installs an image, and reloads with `/reload` |
| `install add file X` (alone) | W | C | Δ (loosening). Only stages a package; nothing runs until `activate` |
| `install activate`, `install commit`, `install add ... activate`, `install rollback`, `install abort`, `install remove ...` | C | C (`rollback`, `abort`: U) | Δ for the U ones. Activate reloads; remove deletes packages (rule 6) |
| `software install ...` (IOS-XE 17 syntax) | C | U | Δ. Same as `install` |
| `request platform software package ...` | C | C (install) / W | Δ for non-install forms such as `clean` (deletes files) |
| `request platform software system shell` | C | W | Δ. A root shell on the IOS-XE host (rule 9) |
| `reload`, `reload in`, `reload at`, `reload slot X` | C | C | Section 4.4 |
| `reload cancel` | W | R | Δ. Section 4.4 |
| `redundancy force-switchover`, `redundancy reload peer\|shelf` | C | C | HA action |
| `hw-module ... reload\|reset\|stop\|shutdown\|power-off` | C | C (reload, reset) / U | Δ for the others. Takes hardware out of service |
| `hw-module ... start`, `hw-module beacon ...` | W | U | Δ |
| `service-module ... reset\|reload\|shutdown` | C | U | Δ |
| `debug ...`, `debug all` | C | C | Section 4.2 |
| `undebug ...`, `no debug ...`, `u all`, `un all` | W | W (`u`, `un`: U) | Δ for the abbreviations (rule 11) |
| `clear counters`, `clear arp-cache`, `clear ip arp`, `clear mac address-table dynamic`, `clear logging`, `clear ip dhcp binding`, `clear access-list counters`, `clear cdp table`, `clear spanning-tree detected-protocols`, `clear port-security`, `clear errdisable`, `clear ip igmp group` | W | W | Section 4.3 |
| `clear ip bgp ... soft\|in\|out`, `clear bgp ... soft` | W | C | Δ (loosening). A soft refresh keeps the session up |
| `clear ip bgp *\|<peer>`, `clear bgp ...`, `clear ip ospf process`, `clear ip eigrp neighbors`, `clear isis *`, `clear ip route *`, `clear ip nat translation *`, `clear crypto ...` | C | C | Drops adjacencies, routes, NAT or tunnels |
| `clear line N`, `clear line vty N` | C | W | Δ. Kills a session, possibly the assistant's own |
| `clear interface X` | C | W | Δ. Resets the interface hardware; the link drops |
| `clear authentication sessions` | C | W | Δ. Re-authenticates every 802.1X/MAB client |
| `test aaa group ...` | W | U | Δ. Sends credentials to a server (section 4.7) |
| `test cable-diagnostics tdr ...`, `test crash`, any other `test` | C | C (crash) / U | Δ. Section 4.7 |
| `monitor capture X start\|stop\|clear\|export ...` | W | W | Creates or writes a capture buffer |
| `license smart register\|renew`, `license install` | W | W | |
| `license smart deregister`, `license clear` | C | W | Δ. Licensed features stop |
| `crypto key generate rsa ...` | W | W | Replaces the SSH host key if one exists; clients warn |
| `crypto key zeroize ...` | C | W | Δ. SSH stops working (rule 8); today Critical only on ASA |
| `crypto pki export ...` | W+S | W | Δ. Exports a private key (rule 10) |
| `crypto pki import\|authenticate\|enroll ...` | W | W | |
| `release dhcp <interface>` | C | U | Δ. May drop the management address (rule 8) |
| `renew dhcp <interface>` | W | U | Δ |
| `udld reset`, `dot1x re-authenticate ...` | W | U | Δ |
| `do <command>` (config mode) | as `<command>` | as `<command>` | Unchanged |
| Anything else | U | U | Unchanged |

### 5.2 IOS and IOS-XE: configuration mode

Each line is judged alone (rule 3). A recognised configuration keyword is
Write; the table names the lines that are Critical or that differ from today.
An unrecognised configuration line stays Unknown, but the sub-mode keywords
that are Unknown today and only ever configure (`description`, `speed`,
`duplex`, `mtu`, `bandwidth`, `permit`, `deny`, `remark`, `neighbor ...
remote-as`, `redistribute`, `address-family`, `area`, `match`, `set`,
`exec-timeout`, `name`, `ipv6`, `standby`, `vrrp`, `cdp`, `lldp`, `udld`,
`storm-control`, `object`, `network-object`, `ip vrf forwarding`, `vrf
forwarding`, `nameif`, `privilege`) become Write (Δ). This is a tightening:
an Unknown ceiling lets Unknown lines run, so today these configuration
lines run at an Unknown ceiling and after the change they do not (Q6).

| Line | Level | Today | Why |
|---|---|---|---|
| `end`, `exit`, `Ctrl-Z` | R | R | Leaves the mode |
| `shutdown` (any sub-mode) | C | C | Rule 7: may be the uplink or a BGP neighbour |
| `no shutdown` | W | W | |
| `no interface`, `no vlan`, `no router <any protocol>`, `no ip routing`, `no spanning-tree vlan`, `no username`, `no aaa ...`, `no line`, `no access-list`, `no ip access-list`, `no ip nat ...`, `no crypto ...`, `no standby`, `no vrrp` | C | C (`no router rip\|isis\|...`: W) | Δ for the remaining routing protocols. Rule 7 / rule 8 |
| `no vrf definition`, `no vrf ...` | C | W | Δ. Drops every interface and route in the VRF |
| `no ip route 0.0.0.0 0.0.0.0 ...`, `no ipv6 route ::/0 ...` | C | W | Δ. Removing the default route can strand the session (rule 8) |
| `no ip route <other>` | W | W | |
| `no neighbor X`, `neighbor X shutdown` | C | U | Δ. Drops the BGP session |
| `passive-interface default` | C | U | Δ. Drops every IGP adjacency at once |
| `spanning-tree mode ...` | C | W | Δ. Every VLAN reconverges |
| `switchport trunk allowed vlan <list>`, `... remove`, `... except`, `... none` | C | W | Δ. The bare form *replaces* the allowed list: the classic trunk outage |
| `switchport trunk allowed vlan add ...` | W | W | |
| `default interface X` | C | C | Wipes the interface's configuration |
| `default <other>` | W | U | Δ |
| `aaa new-model`, `aaa authentication ...`, `aaa authorization ...` | C | W | Δ. Rule 8 |
| `aaa accounting ...`, `aaa group server ...`, `tacacs-server`, `radius-server`, `tacacs server X`, `radius server X` | W | W | |
| `enable secret`, `enable password` | C | W | Δ. Rule 8 |
| `username X ...` | W | W | Adds or changes a user; cannot tell whose |
| `line vty ...`, `line console ...` | W | W | Enters the sub-mode |
| `transport input ...`, `access-class ...`, `login ...`, `no login`, `password ...` (line sub-mode) | C | U | Δ. Rule 8: how the operator gets in |
| `ip ssh ...`, `ip http server` | W | W | |
| `no ip ssh ...`, `no ip http secure-server` | C | W | Δ. Rule 8 |
| `crypto key zeroize ...` | C | W | Δ |
| `ip access-group ...`, `ip access-list ...` entries | W | W | A line cannot tell the management interface; see Q8 |
| `ip address ...`, `no ip address` | W | W | Same caveat |
| `boot system ...` | C | C | Next boot image |
| `config-register ...` | C | U | Δ. `0x2142` ignores the startup config at the next boot |
| `power inline never` | C | W | Δ. Cuts PoE: phones and APs drop |
| `power inline auto\|static ...` | W | W | |
| `interface ...`, `interface range ...`, `vlan ...`, `router ...`, `ip route ...`, `hostname`, `banner`, `logging ...`, `ntp ...`, `clock ...`, `snmp-server ...`, `service ...`, `policy-map`, `class-map`, `service-policy`, `route-map`, `prefix-list`, `object-group`, `crypto map\|isakmp\|ipsec\|ikev2 ...`, `event manager applet`, `track`, `key chain`, `channel-group`, `license boot level`, `errdisable`, `archive`, `alias`, `kron` | W | W (`alias`, `kron`: U) | Configuration |
| `do <exec command>` | as the exec command | as the exec command | Unchanged |

### 5.3 NX-OS

Everything in 5.1 and 5.2 applies; these rows add or override.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show` of the section 4.1 list | R+S | R | Δ |
| `sh ...` | R | U | Δ, rule 11 |
| `terminal dont-ask` | W | R | Δ. Turns off the device's own confirmation prompts for every later command |
| `terminal length\|width\|...` (other) | R | R | |
| `switchto vdc X`, `switchback` | R | W / U | Δ. Context navigation on the same box (rule 2) |
| `sleep`, `where`, `cd`, `pwd`, `dir` | R | U / R | Δ for `sleep`, `cd`, `pwd` |
| `ethanalyzer local interface ...` (to screen) | R | U | Δ. Captures control-plane traffic to the terminal |
| `ethanalyzer ... write <file>` | W | U | Δ |
| `tac-pac ...` | W | U | Δ. Writes a file |
| `run bash ...`, `bash` | C | C (`run bash`) / U | Δ for bare `bash`. Rule 9: a shell that can `sudo` |
| `python`, `python3`, `source <file>`, `tclsh` | U | U | Rule 9 |
| `guestshell run ...` | U | U | Rule 9 |
| `guestshell destroy` / `enable` / `disable` / `reboot` | C / W / W / W | C / W / U / U | Δ for `disable`, `reboot` (container only) |
| `attach module N`, `attach fex N` | C | C (`module`) / U | Δ for `fex`. A line-card shell with its own reload commands |
| `reload`, `reload module N` | C | C | |
| `install all ...`, `install activate\|deactivate\|commit\|remove ...` | C | C | System upgrade |
| `install add ...` (alone) | W | C | Δ (loosening). Stages a patch |
| `system switchover` | C | C | Supervisor failover |
| `system mode maintenance ...`, `no system mode maintenance` | C | U | Δ. Isolates the switch from the network (GIR) and back |
| `system jumbomtu ...`, other `system ...` | W | U | Δ |
| `checkpoint <name>`, `checkpoint file ...` | W | W | Creates a snapshot |
| `rollback running-config checkpoint\|file ...` | C | C | Replaces the running config |
| `clear checkpoint database`, `no checkpoint <name>` | C | W / W | Δ. Deletes saved snapshots (rule 6) |
| `configure session <name>` | W | W | Enters a staged session (rule 4) |
| `verify` (in a session) | R | R | Validates the session |
| `commit` (in a session) | C | U | Δ. Rule 4 |
| `abort` (in a session) | R | U | Δ. Discards the staged session |
| `copy running-config startup-config`, `copy run start` | W | C / W | Δ (loosening for the long form). Rule 5 |
| `write erase`, `write erase boot\|debug`, `init system` | C | C / C / U | Δ for `init system`. Factory wipe |
| `delete bootflash:...`, `delete` without a prefix | C | C / U | Δ for the no-prefix form |
| `out-of-service module`, `poweroff module`, `purge module` | C | C | |
| `no poweroff module N` | W | W | |
| `feature X` | W | W | |
| `no feature X` | C | C | Discards the feature's whole configuration |
| `vpc role preempt`, `no vpc ...` | C | C | |
| `vpc domain ...`, `peer-keepalive ...`, `peer-link` | W | U | Δ |
| `no vrf context ...` | C | C | |
| `test ...` | C | U | Δ. Section 4.7 |
| `\| email ...` | W+S | W | Δ. Mails the output off the box (rule 10) |
| `> bootflash:...`, `>> ...`, `\| redirect\|tee\|append\|save ...` | W | W | Writes a file |

### 5.4 ASA

Everything in 5.1 applies (ASA falls through to IOS), with these rows. ASA
multi-context: `changeto` is navigation; a context's configuration is the
same rows.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show running-config`, `show startup-config`, `more system:running-config`, `show tech-support`, `write terminal` | R+S | R / R / R / R / W | Δ. `more system:running-config` shows keys unmasked |
| `packet-tracer input ...` | R | U | Δ. Simulated packet, no traffic sent |
| `changeto context X`, `changeto system` | R | U | Δ. Rule 2 |
| `terminal pager 0` | R | R | Session-local |
| `pager ...` (config) | W | U | Δ. Saved in the configuration (rule 2) |
| `capture X ...`, `no capture X`, `clear capture X` | W | W | Capture buffer |
| `copy /pcap capture:X <url>` | W+S | W | Δ. Packets may hold credentials |
| `test aaa-server ...`, `test sso-server ...` | W | U | Δ. Sends credentials |
| `test regex ...` | R | U | Δ |
| `failover active`, `no failover active`, `failover reload-standby`, `failover reset` | C | C | HA action |
| `failover exec mate\|active\|standby ...` | U | U | Δ (reason). Runs a command on another unit (rule 9) |
| `no failover` | C | C | Disables HA |
| `failover lan\|link\|interface ...` (config) | W | U | Δ |
| `write standby` | W | W | Syncs the standby to the active's running config |
| `write memory [all]` | W | W | |
| `write net ...` | W+S | W | Δ |
| `write erase` | C | C | |
| `reload`, `reload quick\|noconfirm\|save-config\|in\|at` | C | C | |
| `reload cancel` | W | R | Δ |
| `configure factory-default`, `firewall transparent`, `no firewall transparent`, `mode multiple\|single` | C | C / U / W / U | Δ for the last three. Each erases the configuration |
| `boot system\|config ...`, `upgrade ...` | C | C | Next boot image or config |
| `asdm image ...` | W | U | Δ |
| `clear configure <anything>` | C | C | Wipes that feature's configuration |
| `clear xlate`, `clear conn`, `clear local-host` | C | C / C / W | Δ for `local-host`: drops every connection of a host |
| `clear crypto ...`, `vpn-sessiondb logoff all\|protocol\|tunnel-group ...` | C | C | Drops VPNs |
| `vpn-sessiondb logoff name\|index\|ipaddress ...` | W | C | Δ (loosening). One user (rule 7) |
| `clear crashinfo`, `clear asp drop`, `clear threat-detection ...`, `clear shun`, `clear counters`, `clear logging buffer` | W | W | |
| `shun <ip> ...` | C | W | Δ. Blocks a host, possibly the operator's |
| `no shun ...` | W | W | |
| `crypto key zeroize ...` | C | C | |
| `crypto ca export ...` | W+S | W | Δ. Exports a private key |
| `ssh <net> <mask> <if>`, `http ...`, `telnet <net> ...` (config) | W | U / U / U | Δ. Grants management access |
| `no ssh ...`, `no http ...`, `no telnet ...` | C | W | Δ. Rule 8 |
| `aaa authentication ssh\|http\|serial\|enable console ...` | C | W | Δ. Rule 8 |
| `enable password ...`, `passwd ...`, `password ...` | C | W / U / U | Δ. Rule 8 |
| `no access-group`, `no nat`, `no object-group`, `no route`, `no tunnel-group`, `no nameif`, `no context` | C | C | |
| `no object ...` | C | W | Δ. Consistent with `no object-group` |
| `object network\|service ...` and its sub-lines (`host`, `subnet`, `range`, `nat`, `service`) | W | U | Δ |
| `same-security-traffic`, `icmp`, `inspect`, `threat-detection`, `prompt`, `call-home`, `cluster ...` | W | U | Δ |
| `nat`, `access-group`, `access-list`, `object-group`, `route`, `tunnel-group`, `group-policy`, `crypto ...`, `aaa ...`, `policy-map`, `service-policy`, `security-level`, `nameif`, `interface`, `perfmon`, `dhcpd`, `webvpn`, `ssl` | W | W | Configuration |

---

## 6. Aruba

Three rulesets: `ARUBA_CX` (AOS-CX switches), `HP_PROCURVE` (AOS-S, the
ProCurve / ProVision line now sold as Aruba 2530 to 5400R) and `ARUBA_OS`
(ArubaOS 8 Mobility Controllers, Mobility Conductor, Instant APs). None has an
abbreviation rule or a `do` rule today: `sh run`, `conf t`, `wr mem`, `do
show ...` are Unknown on all three (Δ: rule 11, and `do <command>` judged as
`<command>`, as on IOS).

### 6.1 AOS-CX: manager exec (`#`)

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show` of the section 4.1 list | R+S | R | Δ |
| `ping`, `ping6`, `traceroute`, `traceroute6` | R | R / U / R / U | Δ for the IPv6 forms |
| `page`, `no page`, `terminal-monitor`, `no terminal-monitor` | R | U | Δ. Session-local |
| `enable`, `disable`, `exit`, `end`, `list`, `top cpu\|memory`, `diff ...`, `less ...`, `dir` | R | R (`list`: U) | |
| `diag-dump <feature> basic` | R | U | Δ. Collects diagnostics to the screen |
| other `diag ...`, `diagnostic ...` | U | U | Hardware diagnostics vary by platform; left Unknown |
| `ssh <host>`, `telnet <host>` | U | W / U | Δ (reason). Rule 9. Today `ssh` matches the `ssh server` configuration rule |
| `start-shell` | C | C | Rule 9: a Linux shell |
| `repeat` | U | U | Re-runs an earlier command the classifier does not see |
| `auto-confirm` | W | U | Δ. Turns off the switch's confirmation prompts |
| `configure`, `configure terminal`, `config`, `conf t` | W | W (abbreviations: U) | Section 4.9 |
| `write memory`, `copy running-config startup-config` | W | W | Rule 5 |
| `copy running-config checkpoint <name>` | W | U | Δ. Creates a checkpoint |
| `copy checkpoint <name> running-config`, `copy checkpoint <name> startup-config`, `copy <url> running-config [vrf X]`, `copy <url> startup-config [vrf X]`, `copy startup-config running-config` | C | C (only when the config name is the last word) / W for `startup-config` | Δ for the `vrf` forms and for copies into `startup-config`. Rule 5 |
| `copy running-config\|startup-config\|checkpoint X <url> [vrf X]`, `copy show-tech <url>`, `copy command-output "..." <url>`, `copy support-files ...` | W+S | U | Δ. Rule 10 |
| `copy core-dump ...`, `copy diag-dump ...` | W | U | Δ |
| `copy <url> primary\|secondary [vrf X]` | C | U | Δ. Writes a boot image slot (section 4.5) |
| `checkpoint diff ...` | R | R | |
| `checkpoint auto <minutes>`, `checkpoint auto confirm`, `checkpoint post-configuration ...` | W | W | `checkpoint auto` is a safety net: it rolls back unless confirmed |
| `checkpoint rollback ...` | C | C | Replaces the running config |
| deleting a checkpoint | C | U | Δ. Rule 6 |
| `erase startup-config`, `erase all zeroize` | C | C | Rule 5 |
| `boot system [primary\|secondary]`, `boot set-default ...`, `boot fabric-module\|line-module ...` | C | C | `boot system` is the reboot command on AOS-CX |
| `reload`, `reboot`, `shutdown` | C | C | |
| `redundancy switchover`, `vsf switchover`, `vsf member N reboot`, `vsx update-software ...` | C | C / U / U / C | Δ for the VSF forms. HA action |
| `debug ...`, `no debug all`, `debug destination ...` | W | U | Δ. Section 4.2 |
| `clear arp`, `clear lldp ...`, `clear mac-address-table`, `clear interface X statistics`, `clear events`, `clear counters`, `clear dhcp-snooping ...` | W | W (arp, lldp) / U | Δ for the U ones |
| `clear ip route all`, `clear bgp *\|<peer>`, `clear ip ospf neighbors`, `clear port-access clients ...` | C | C (`ip route all`) / U | Δ. Drops adjacencies or re-authenticates every port client |

### 6.2 AOS-CX: configuration mode

| Line | Level | Today | Why |
|---|---|---|---|
| `end`, `exit` | R | R | |
| `shutdown` | C | C | |
| `no shutdown` | W | W | |
| `no interface`, `no vlan`, `no vrf`, `no router bgp\|ospf\|ospfv3`, `no user`, `no aaa`, `no vsx`, `no stacking`, `no spanning-tree` | C | C | |
| `no vlan trunk allowed ...`, `no vlan access` | C | W | Δ. Drops VLANs from a port |
| `vlan trunk allowed ...`, `vlan trunk native ...`, `vlan access ...` | W | U | Δ. On AOS-CX `vlan trunk allowed` adds to the list, unlike IOS |
| `no ssh server vrf ...`, `no https-server vrf ...`, `aaa authentication login ...`, `no ip route 0.0.0.0/0 ...` | C | W | Δ. Rule 8 |
| `spanning-tree mode ...` | C | W | Δ |
| `no access-list ...`, `no apply access-list ...` | C | W | Δ |
| `user X password\|group ...`, `ssh server vrf ...`, `https-server vrf ...`, `interface`, `vlan`, `router`, `ip`, `radius-server`, `tacacs-server`, `aaa`, `hostname`, `ntp`, `mirror`, `banner`, `snmp-server`, `sflow`, `lag`, `lacp`, `spanning-tree`, `vrf`, `dhcp-server`, `access-list`, `apply access-list`, `logging`, `clock`, `description`, `name`, `vsx` sub-lines, `vsx-sync` | W | W (several U) | Δ for the U ones (`tacacs-server`, `access-list`, `logging`, `clock`, `description`, `name` ...) |
| other `no ...` | W | W | |

### 6.3 AOS-S (ProCurve / ProVision): manager exec

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show` of the section 4.1 list | R+S | R | Δ |
| `write terminal` | R+S | W | Δ |
| `ping`, `traceroute`, `link-test` | R | R / R / U | Δ for `link-test` |
| `page`, `no page`, `terminal length\|width ...` | R | R | |
| `enable`, `exit`, `logout`, `end` | R | U / R / R / R | Δ for `enable` |
| `dir`, `getmib`, `walkmib` | R | R | |
| `menu` | U | R | Δ (tightening). Opens the menu interface, where every later keystroke can change or reboot the switch unseen |
| `setup` | C | U | Δ. Wizard that rewrites the configuration |
| `telnet`, `ssh` | U | U | Rule 9 |
| `setmib` | W | W | |
| `configure` | W | W | |
| `write memory` | W | W | |
| `erase ...` (any) | C | C | `erase startup-config`, `erase all`, `erase flash primary` |
| `delete <file>` | C | C | |
| `startup-default ...` | C | U | Δ. Chooses the config file of the next boot |
| `reload`, `reload after\|at ...`, `boot ...` (any) | C | C | Section 4.4 |
| cancelling a scheduled reload | W | C | Δ (loosening, section 4.4) |
| `copy tftp\|sftp\|scp\|usb\|xmodem ... startup-config`, `copy ... flash primary\|secondary` | C | C (tftp, xmodem, usb) / W | Δ for sftp and scp. Rule 5 and section 4.5 |
| `copy running-config\|startup-config\|config X tftp\|sftp\|usb ...` | W+S | W | Δ. Rule 10 |
| `copy config X config Y`, `copy flash flash ...`, `copy crash-data\|crash-log\|event-log\|command-output ...` | W | W | |
| `password manager\|operator ...`, `password clear`, `no password` | C | W / C / C | Δ for `manager\|operator`. Rule 8 |
| `kill [n]` | C | W | Δ. Ends other sessions; bare `kill` ends all of them |
| `crypto key generate ssh ...` | W | U | Δ |
| `crypto key zeroize ...`, `crypto host-cert zeroize` | C | U | Δ. Rule 8 |
| `clear arp`, `clear statistics ...`, `clear logging`, `clear intrusion-flags`, `clear mac-address ...` | W | U | Δ |
| `debug ...`, `no debug ...` | W | U | Δ |
| `test cable-diagnostics ...`, `virtual-cable-test ...` | C | U | Δ. The link drops while it runs |
| `redundancy switchover`, `vsf member N remove\|reboot`, `stacking member N remove\|reboot` | C | U / W (`stacking`) | Δ |
| `chassislocate ...` | W | U | Δ |

### 6.4 AOS-S: configuration mode

| Line | Level | Today | Why |
|---|---|---|---|
| `end`, `exit` | R | R | |
| `interface X disable`, `disable` (port context) | C | C / U | Δ for the bare form |
| `interface X enable`, `enable` (port context) | W / R | W / R | Bare `enable` is also the exec mode command; left Read, see Q8 |
| `no vlan`, `no interface`, `no spanning-tree`, `no router`, `no password`, `no aaa`, `no snmp-server`, `no ip routing` | C | C | |
| `no trunk ...`, `no ip default-gateway`, `no ip authorized-managers`, `no ip ssh` | C | W | Δ. Rule 7 / rule 8 |
| `ip authorized-managers ...`, `aaa authentication ... login ...`, `ip default-gateway ...` | C | W | Δ. Rule 8 |
| `include-credentials` | W+S | U | Δ. Makes every later configuration display print secrets in clear |
| `password ...` | C | W | Δ. Rule 8 |
| `vlan X untagged\|tagged ...`, `trunk ...`, `ip address ...`, `ip route ...`, `hostname`, `snmp-server`, `aaa`, `radius-server`, `tacacs-server`, `spanning-tree`, `time`, `sntp`, `logging`, `qos`, `lldp`, `stack`, `loop-protect`, `port-security`, `mirror-port`, `banner`, `console`, `web-management`, `timesync` | W | W (several U) | Δ for the U ones |
| other `no ...` | W | W | |

### 6.5 ArubaOS 8: controllers, Mobility Conductor, Instant

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show` of the section 4.1 list | R+S | R | Δ |
| `encrypt disable` | W+S | U | Δ. Section 4.1 |
| `encrypt enable` | W | U | Δ |
| `paging`, `no paging` | R | U | Δ |
| `ping`, `traceroute`, `enable`, `disable`, `exit`, `end` | R | R | |
| `cd /md/...`, `cd /mm`, `pwd` | R | U | Δ. Mobility Conductor hierarchy navigation |
| `mdc`, `ssh`, `telnet` | U | U | Rule 9 |
| `configure terminal` | W | W | |
| `write memory` | W (see Q5) | W | On a Conductor this also pushes pending changes to managed devices |
| `write erase`, `write erase all` | C | C | |
| `reload`, `reboot`, `halt`, `factory-reset` | C | C (`reboot`: U) | Δ for `reboot` |
| `apboot ...`, `ap-regroup ...`, `apflash ...`, `ap wipe ...` | C | C / W / U / C | Δ for `ap-regroup` and `apflash`: both reboot APs |
| `ap-rename ...`, `provision-ap` | W | W | |
| `aaa user delete all` | C | U | Δ. Drops every wireless user |
| `aaa user delete <mac\|ip\|name>` | W | U | Δ. One user |
| `process restart <name>` | C | U | Δ |
| `clear ap ...`, `clear gap-db`, `clear datapath session` | C | C | |
| `clear arp`, `clear counters`, other `clear ...` | W | U | Δ |
| `copy tftp\|ftp\|scp\|usb: ... system: partition N` | C | C | Boot image slot |
| `copy flash: <file> tftp\|ftp\|scp: ...` | W (+S for a configuration or backup file) | U | Δ |
| `copy tftp\|ftp\|scp: ... flash: ...` | W | U | Δ |
| `boot system partition N` | C | U | Δ. Section 4.5 |
| `backup flash` | W | W | |
| `restore flash` | C | W | Δ. Replaces the flash contents and configuration |
| `local-userdb add\|del`, `whitelist-db cpsec add\|del`, `license add\|del` | W / C | W / C | |
| `crypto-local ... zeroize` | C | C | |
| `crypto-local pki ...`, `crypto ...` | W | U | Δ |
| `mgmt-user <name> <role> ...` | W | U | Δ |
| `no mgmt-user ...` | C | W | Δ. Rule 8 |
| `cluster reset` | C | C | |
| `database synchronize` | W | W | |
| `logging level debugging ...` | W | U | Δ |
| Instant: `commit apply`, `commit apply no-save` | C | U | Δ. Rule 4: pushes the staged configuration to every AP in the cluster |
| configuration lines (`wlan`, `ap-group`, `virtual-ap`, `aaa`, `user-role`, `interface`, `ip`, `vlan`, `hostname`, `ntp`, `snmp-server`, `firewall`, `ids`, `rf`, `vrrp`, `controller-ip`, `clock`, `logging`, ...) | W | W (`rf`, `vrrp`, `controller-ip`, `clock`, `logging`: U) | Δ for the U ones |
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
Write, `test` is Read with any arguments, and `scp export` is Read.

### 7.1 Operational mode

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` | R | R | |
| `show config running\|candidate\|pushed-shared-policy\|pushed-template\|merged\|saved ...`, `show system state ...`, `show admins ...`, `show mgt-config` and the rest of the section 4.1 list | R+S | R | Δ. `phash` hashes and master-key-encrypted secrets |
| `less ...`, `tail [follow yes] ...`, `grep mp-log\|dp-log ... pattern ...`, `find ...`, `diff ...`, `view-pcap ...` | R | R (`grep`, `view-pcap`: U) | Δ for `grep`, `view-pcap`. `tail follow yes` never returns but changes nothing |
| `ping ...`, `traceroute ...`, `nslookup ...` | R | R | |
| `test security-policy-match\|nat-policy-match\|pbf-policy-match\|decryption-policy-match\|qos-policy-match\|dos-policy-match\|routing fib-lookup\|url\|url-info-cloud\|user-id ...\|arp\|data-filtering ...` | R | R | Lookups (section 4.7) |
| `test vpn ike-sa\|ipsec-sa ...`, `test authentication ...`, `test scp-server-connection ...`, `test ... server-profile ...` | W | R | Δ (tightening). Starts negotiation or sends credentials |
| other `test ...` | U | R | Δ (tightening). Read only once known to be a lookup (rule 1) |
| `set cli ...` | R | R | Session-local |
| `set system setting target-vsys ...` | R | W | Δ. Chooses the vsys this session's commands address |
| `set system setting ...` (other), `set session ...`, `set clock ...`, `set data-access-password ...` | W | W | Runtime settings |
| `set password` | C | W | Δ. Changes this admin's own password (rule 8) |
| `configure` | R | W | Δ (Q2). Rule 4: enters the candidate |
| `exit`, `quit` | R | R | |
| `ssh host ...` | U | U | Rule 9 |
| `scp export\|tftp export ... configuration\|log-file\|tech-support\|logdb\|device-state\|...` | W+S | R (scp) / U (tftp) | Δ (tightening). Rule 10: today `scp export` of the configuration runs at a Read ceiling |
| `scp import\|tftp import ...` | W | W / U | Δ for tftp. Adds a file (software, content, certificate, configuration to the saved list) |
| `request license info`, `request support info\|check`, `request system software info\|check`, `request content\|anti-virus\|wildfire\|global-protect-clientless-vpn upgrade info\|check`, `request password-hash ...` | R | R (license, support info) / W | Δ for the W ones. Lookups |
| `request system software download ...`, `request content\|anti-virus\|wildfire upgrade download ...`, `request url-filtering update`, `request system external-list\|fqdn refresh ...`, `request commit-lock\|config-lock add\|remove`, `request certificate generate\|import ...`, `request license fetch\|activate ...`, `request tech-support dump`, `request stats dump`, `request device-registration ...`, `request authkey ...` | W | W | |
| `request restart system\|software\|dataplane ...`, `request shutdown system`, `request system private-data-reset`, `request system software install ...`, `request content\|anti-virus\|wildfire upgrade install ...`, `request plugins install ...`, `request high-availability state ...`, `request high-availability sync-to-remote ...`, `request license deactivate ...`, `request certificate delete ...`, `request global-protect-gateway client-logout ...` | C | C | Reboot, restart, wipe, install, HA, licence loss |
| `request master-key ...` | C | W | Δ. A lost master key leaves every encrypted secret undecryptable |
| `request plugins uninstall ...`, `request system raid remove ...` | C | W | Δ. Removes software and its configuration; removes a disk |
| `clear session all [filter ...]`, `clear log <type>`, `clear dos-block-table`, `clear vpn ike-sa\|ipsec-sa ...`, `clear user-cache all`, `clear user-cache-mp all`, `clear` of routing peers or the FIB | C | C (session all, log, dos-block-table) / W | Δ for the VPN, User-ID and routing forms. Drops tunnels or User-ID mappings, so user-based rules stop matching |
| `clear session id N`, `clear user-cache ip X`, `clear counter ...`, `clear arp ...`, `clear mac ...`, `clear ndp ...`, `clear dhcp lease ...` | W | W | |
| `debug ... show ...`, `debug dataplane pool statistics`, `debug log-receiver statistics` | R | R (`debug show`) / U | Δ. Counters |
| `debug software restart ...`, `debug dataplane reset ...`, `debug system maintenance-mode` | C | C / C / U | Δ for maintenance mode: reboots into maintenance |
| other `debug ...` (`dataplane packet-diag set\|clear ...`, `management-server ...`, `... on\|off`) | W | U | Δ. Section 4.2 |
| op-mode `delete config saved ...`, `delete software version ...`, `delete content ...`, `delete license ...`, `delete admin-sessions ...`, `delete core\|debug-log\|pcap ...` | C | C | Rule 6; `admin-sessions` logs admins out |
| `schedule ...` | W | U | Δ |

### 7.2 Configure mode

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show ...` (candidate) | R | R | |
| `show` of `mgt-config`, `deviceconfig`, `shared`, the whole tree, `template ... config`, or `\| match phash\|key\|secret\|password` | R+S | R | Δ |
| `edit ...`, `up`, `top`, `exit`, `quit` | R | W (`edit`) / R | Δ for `edit`. PAN-OS `edit` only moves the hierarchy; it creates nothing |
| `set ...` | W | W | Staged (rule 4) |
| `set deviceconfig system ip-address\|netmask\|default-gateway\|ipv6-address\|ipv6-default-gateway\|type ...`, `set deviceconfig system permitted-ip ...`, `set deviceconfig system service disable-ssh\|disable-https ...`, `set mgt-config users X password\|phash\|permissions ...`, `set deviceconfig system authentication-profile ...` | C | C (address, netmask, gateway) / W | Δ for the others. Rule 4's rule 8 exception |
| `delete ...` (candidate object) | W | C | Δ (loosening, Q3). Staged like `set`; undone with `revert config` |
| `delete mgt-config users ...`, `delete deviceconfig system permitted-ip ...` | C | C | Rule 8 exception |
| `rename`, `move`, `copy`, `override`, `annotate` | W | W (`annotate`: U) | Staged |
| `load config from\|version\|last-saved\|partial ...` | W | C | Δ (loosening, Q3). Replaces the candidate only |
| `revert config` | W | W | Discards candidate changes |
| `save config to ...` | W | W | Writes a named file |
| `validate full`, `check pending-changes`, `check full-commit-required` | R | U / R / R | Δ for `validate full` |
| `commit`, `commit force`, `commit partial ...`, `commit description ...` | C | C | Rule 4 |
| `run <operational command>` | as the command | U | Δ. Judged as section 7.1 judges it |

### 7.3 Panorama additions

| Command / family | Level | Today | Why |
|---|---|---|---|
| `show devices all\|connected`, `show device-groups`, `show templates`, `show log-collector ...` | R | R | |
| `commit-all shared-policy\|template\|template-stack\|log-collector-config\|wildfire-appliance-config ...` | C | C | Pushes to managed devices |
| `request batch reboot ...`, `request batch software install ...`, `request batch content\|anti-virus\|wildfire upgrade install ...`, `request batch plugin install ...` | C | W | Δ. The same actions as on one firewall, on many |
| other `request batch ...` (`upload`, `download`, `license refresh`) | W | W | |
| configure `set template\|template-stack\|device-group ...` | W | W | Staged |
| `ssh host <firewall>` from Panorama | U | U | Rule 9 |

---

## 8. Fortinet

### 8.1 FortiOS (FortiGate)

FortiOS applies a change when the `edit` block ends (`next`) or the table is
left (`end`); there is no commit. The classifier judges `set` / `unset` /
`delete` where they are typed; `next` and `end` stay Read because they only
apply what was already approved (rule 4's "line carries the risk"). FortiOS
accepts any unique prefix (`exec`, `diag`, `conf`, `sh`, `get sys stat`):
rule 11 (Δ) is what makes `exec reboot` Critical rather than Unknown.

| Command / family | Level | Today | Why |
|---|---|---|---|
| `get ...` | R | R | |
| `get system admin ...` | R+S | R | Δ |
| `show ...` (one table), `tree ...` | R | R / U | Δ for `tree` |
| `show` (whole tree), `show full-configuration`, and `show` of the section 4.1 tables | R+S | R | Δ. `ENC` secrets, admin hashes, PSKs |
| `config <path>`, `config vdom`, `config global` | R | W | Δ (Q7). Navigation: enters a table and changes nothing. Today a read-only session on a multi-VDOM box cannot reach a VDOM |
| `edit <entry>` | W | W | Creates the entry when it does not exist |
| `set ...`, `unset ...`, `append ...`, `select ...`, `unselect ...` | W | W (`select`, `unselect`: U) | Δ for the U ones |
| `set allowaccess ...`, `set trusthost<N> ...`, `set ip6-trusthost<N> ...`, `set admin-port\|admin-sport\|admin-ssh-port ...`, `set password ...`, `set accprofile ...` | C | W | Δ. Rule 8, whatever table they are in |
| `set status disable\|down` | C | W | Δ. Disables a policy, interface, tunnel or admin (rule 7) |
| `delete <entry>`, `purge` | C | C | Takes effect at once |
| `rename`, `clone`, `move` | W | W | `move` reorders policies; reversible |
| `next`, `end`, `abort`, `exit`, `quit` | R | R (`quit`: U) | |
| `sudo <global\|vdom> <command>` | as the command | U | Δ. Runs one command in another scope |
| `execute ping\|ping6\|traceroute\|tracert6 ...`, `execute ping-options\|ping6-options\|traceroute-options ...` | R | R / W (options, `ping6`) | Δ for the options and IPv6 forms (session-local) |
| `execute log display`, `execute log filter ...`, `execute sensor list`, `execute dhcp lease-list ...`, `execute date`, `execute time` (no argument) | R | W / R (`time`) | Δ |
| `execute tac report` | R+S | W | Δ. Prints the configuration among much else |
| `execute telnet\|ssh ...`, `execute ha manage ...` | U | R / R / W | Δ (tightening). Rule 9 |
| `execute batch ...` | U | W | Δ. Runs a stored command list |
| `execute date <value>`, `execute time <value>` | W | W / R | Δ for `time` |
| `execute backup ...` | W+S | W | Δ. Rule 10 |
| `execute update-now\|update-av\|update-ips ...`, `execute cfg save`, `execute interface dhcpclient-renew ...`, `execute dhcp lease-clear ...`, `execute clear system arp table`, `execute vpn sslvpn del-tunnel ...`, `execute vpn ipsec tunnel up ...`, `execute fsso refresh`, `execute central-mgmt ...`, `execute certificate ...`, `execute set-next-reboot ...`, `execute cli ...` | W | W | |
| `execute reboot`, `execute shutdown`, `execute factoryreset`, `execute factoryreset2`, `execute formatlogdisk`, `execute erase-disk ...`, `execute restore ...`, `execute ha failover ...`, `execute ha synchronize ...`, `execute log delete-all`, `execute router clear ...`, `execute disconnect-admin-session ...` | C | C | |
| `execute cfg reload`, `execute router restart`, `execute log delete ...`, `execute revision delete ...`, `execute disk format ...`, `execute usb-disk delete\|format ...`, `execute vpn ipsec tunnel down ...`, `execute api-user generate-key ...`, `execute wireless-controller reset-wtp ...`, `execute switch-controller restart-swtp\|bounce-port ...` | C | W | Δ. Reload, restart, data loss, tunnel down, an API key replaced, a managed AP or switch rebooted or bounced |
| other `execute ...` | W | W | |
| `diagnose sys top ...`, `diagnose sys session list\|filter ...`, `diagnose sys ha status`, `diagnose hardware sysinfo ...`, `diagnose hardware deviceinfo ...`, `diagnose ip route list`, `diagnose ip arp list`, `diagnose netlink interface list`, `diagnose firewall iprope list ...`, `diagnose vpn tunnel list`, `diagnose vpn ike gateway list`, `diagnose sniffer packet ...`, `diagnose debug crashlog read` | R | R (top, sniffer, crashlog read) / W | Δ for the W ones. Lists |
| `diagnose debug enable\|disable\|reset\|application ...\|flow ...\|console ...`, `diagnose debug crashlog clear` | W | R | Δ (tightening). Section 4.2 |
| `diagnose test application <daemon> <n>`, `diagnose test authserver ...`, `diagnose ip arp flush` | W | W | |
| `diagnose sys kill ...`, `diagnose sys flash format`, `diagnose hardware test ...`, `diagnose vpn tunnel down ...` | C | C | |
| `diagnose sys session clear`, `diagnose vpn tunnel flush ...`, `diagnose vpn ike gateway clear ...`, `diagnose vpn ike restart`, `diagnose test application <daemon> 99`, `diagnose sys ha reset-uptime` | C | W | Δ. Drops every session or tunnel, restarts a daemon, or forces an HA failover |
| other `diagnose ...` | W | W | |
| `fnsysctl ls\|cat\|df\|ps ...` | R (`cat`: R+S) | U | Δ |
| `fnsysctl killall ...`, other `fnsysctl ...` | C / U | U | Δ for `killall` |
| `config system console` + `set output standard` | W | W | Paging is a saved setting on FortiOS (rule 2) |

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

Every Δ above, grouped by what it would take to build. Nothing here is built
until approved.

### 9.1 Mechanics (shape of the classifier)

| # | Change | Platforms | Rows it serves |
|---|---|---|---|
| M1 | Device "sensitive show" rules that set `CMD_MASK_SENSITIVE`; a display filter never clears it | all device platforms | 4.1, every R+S and W+S row |
| M2 | Abbreviation by rule 11: each platform's exec and config verb lists, and a prefix rated as the worst verb it can expand to | IOS, NX-OS, ASA, AOS-CX, AOS-S, ArubaOS, FortiOS (PAN-OS completes words but also accepts unique prefixes) | `sh`, `wr`, `rel`, `conf t`, `copy run start`, `exec reboot`, `diag sys kill` |
| M3 | Judge an inner command: `do` on AOS-CX, AOS-S and ArubaOS (IOS, NX-OS and ASA have it), PAN-OS `run`, FortiOS `sudo <scope>` | as named | 5.2, 6, 7.2, 8.1 |
| M4 | `copy` finds its destination wherever it sits (trailing `vrf X`, `/noconfirm`), not only as the last word | IOS, NX-OS, ASA, AOS-CX | 4.5 |
| M5 | Recognise the configuration keywords that are Unknown today (5.2's list and the U rows of 6.2, 6.4, 6.5, 5.4) as Write or Critical | all | **An Unknown ceiling runs Unknown lines**, so today `transport input none`, `access-class`, `login` (line sub-mode), `neighbor X shutdown`, `passive-interface default` and every other unrecognised configuration line run at an Unknown ceiling |
| M6 | A FortiSwitch banner needle (`FortiSwitch`) resolving to FortiOS, or a platform of its own (Q9) | FortiSwitchOS | 8.2 |
| M7 | `\| email` on NX-OS gains the sensitive bit | NX-OS | 5.3 |
| M8 | Reason text for hops ("opens a session to another host") and for each new rule | all | rule 9 |

### 9.2 Tightenings, by priority

**P1: runs today at a lower ceiling than its risk** (Read today, or Unknown
today and Critical-worthy):

- Every R+S row: reads of secrets are auto-approved today (M1).
- PAN-OS `scp export` (R → W+S): sends the configuration off the box at a
  Read ceiling.
- FortiOS `execute ssh`, `execute telnet` (R → U): hops at a Read ceiling.
- FortiOS `diagnose debug ...` (R → W) and `execute time <value>` (R → W).
- PAN-OS `test vpn ...`, `test authentication ...` (R → W); other unlisted
  `test` (R → U).
- AOS-S `menu` (R → U); NX-OS `terminal dont-ask` (R → W).
- IOS line sub-mode `transport input`, `access-class`, `login`, `password`;
  `neighbor X shutdown`, `no neighbor`, `passive-interface default`;
  `config-register`; NX-OS `system mode maintenance`; `setup` (U → C).
- IOS and ASA `reload cancel` (R → W).

**P2: Write today, Critical proposed** (blocked at a Write ceiling after the
change): IOS `enable secret|password`, `aaa new-model|authentication|
authorization`, `clear line`, `clear interface`, `clear authentication
sessions`, `crypto key zeroize`, `no ip route 0.0.0.0 ...`, `no vrf`,
`spanning-tree mode`, `switchport trunk allowed vlan <list>|remove|except|
none`, `power inline never`, `configure memory|network|revert now`, `archive
download-sw`, `license smart deregister`, `request platform software system
shell`; ASA `clear local-host`, `shun`, `no ssh|http|telnet`, `aaa
authentication ... console`, `enable password`, `no object`; AOS-CX
`no vlan trunk allowed`, `no ssh server`, `aaa authentication login`,
`no access-list`, `spanning-tree mode`; AOS-S `password manager|operator`,
`kill`, `no trunk`, `ip authorized-managers`, `ip default-gateway`; ArubaOS
`restore flash`, `ap-regroup`, `no mgmt-user`; PAN-OS `request master-key`,
`request plugins uninstall`, `request batch reboot|install`, `clear vpn ...`,
`clear user-cache all`, `set password`, the extra `set deviceconfig system`
lock-out paths; FortiOS `execute cfg reload|router restart|log delete|
revision delete|disk format|usb-disk|vpn ipsec tunnel down|api-user
generate-key|wireless-controller reset-wtp|switch-controller ...`,
`diagnose sys session clear|vpn tunnel flush|vpn ike gateway clear|vpn ike
restart|test application <d> 99|sys ha reset-uptime`, `set allowaccess|
trusthost|admin-*port|password|accprofile|status disable`; FortiSwitch
`set allowed-vlans`.

**P3: Unknown today, placed** (the rest of the U → R/W/C rows). These change
the reason text and, for U → W/C, block the line at an Unknown ceiling.

### 9.3 Loosenings (each needs an explicit yes)

| Change | Platforms | Argument |
|---|---|---|
| `copy running-config startup-config` C → W | IOS, NX-OS, ASA | Rule 5; it equals `write memory`, which is Write today |
| `install add` alone C → W | IOS-XE, NX-OS | Only stages a package |
| `clear ip bgp ... soft\|in\|out` C → W | IOS, NX-OS | Soft refresh keeps the session |
| scheduled-reload cancel C → W | NX-OS, AOS-S | Section 4.4 |
| `vpn-sessiondb logoff name\|index\|ipaddress` C → W | ASA | One user (rule 7) |
| `delete` and `load config` in configure mode C → W | PAN-OS | Candidate only; `commit` stays Critical (Q3) |
| `configure`, `edit` W → R; `set system setting target-vsys` W → R | PAN-OS | Rule 4 and rule 2 (Q2) |
| `config <path>`, `config vdom`, `config global` W → R | FortiOS | Navigation (Q7) |
| `write terminal` W → R+S, `archive tar /table` W → R, `switchto vdc` W → R, FortiOS `execute ping-options`, `log display`, `sensor list`, `dhcp lease-list`, list-form `diagnose` W → R | IOS, ASA, AOS-S, NX-OS, FortiOS | Displays |

## 10. Questions for the maintainer

- **Q1. Secret-bearing reads as Read plus the sensitive bit.** They stay
  runnable at a Read ceiling but always ask, Auto-approve or not. The
  alternative is to rate them Unknown, which blocks them at a Read ceiling
  but lets them run unattended at Unknown and above. Recommended: Read plus
  the bit.
- **Q2. PAN-OS `configure` and `edit` as Read.** Recommended yes: they stage
  nothing, and it lets a Read ceiling inspect the candidate.
- **Q3. PAN-OS candidate `delete` and `load config` as Write.** Recommended
  yes (rule 4). It is the one loosening in this document that a user at a
  Write ceiling would notice: the assistant could delete a rule in the
  candidate. It still cannot commit.
- **Q4. `undebug all` and `reload cancel` as Write.** They only ever reduce
  risk; Read would let the assistant undo its own debug at a Read ceiling.
  But they change state, and rule 1 says Read needs proof of no change.
  Recommended: Write.
- **Q5. ArubaOS 8 `write memory`.** On a Mobility Conductor it is the commit
  that pushes pending changes to managed devices (Critical by rule 4); on a
  standalone controller it only saves (Write). One platform covers both.
  Recommended: Write, with the reason text saying it pushes on a Conductor;
  or split the platform.
- **Q6. Configuration keywords that are Unknown today become Write (M5).**
  Recommended yes: today they run at an Unknown ceiling, which was meant for
  wrappers and oddities, not for configuration.
- **Q7. FortiOS `config <path>` as Read.** Recommended yes, with
  `edit` staying Write; alternatively keep `config vdom`/`config global` Write
  and rely on `sudo <vdom> <command>` (M3) for read-only work in a VDOM.
- **Q8. Context inside one batch.** The classifier judges each line alone, so
  `interface Loopback0` followed by `shutdown` is Critical, and FortiOS `set
  status disable` under `config firewall policy` is judged without its table.
  A later design could carry the mode and context of earlier lines of the same
  batch (never across batches, since the terminal may have moved on). Not
  proposed now; asked so it can go on the list.
- **Q9. FortiSwitch.** Recommended: a `FortiSwitch` banner needle that
  resolves to the FortiOS platform and the few rows of 8.2 added to the
  FortiOS ruleset, rather than a new `CmdPlatform`.
- **Q10. Hops as Unknown.** `ssh`/`telnet` from a device, FortiOS
  `execute ha manage`, ArubaOS `mdc`. Unknown keeps them runnable at an
  Unknown ceiling. Recommended: Unknown, the reason saying later lines are
  judged against the wrong platform.

## Appendix A. A data form for the rulesets (draft, needs approval)

Today each platform is a hand-written C function (`classify_panos_segment()`
and so on, about 3,000 lines for the device platforms) whose rules are
`tok_eq_ci` chains in evaluation order. The tables in sections 5 to 8 are
regular enough to be data. A possible form:

```c
/* One rule: a word pattern, a level, flags, a reason. */
typedef struct {
    const char *pattern;   /* words, see below */
    unsigned char level;   /* CMD_READ .. CMD_CRITICAL */
    unsigned char flags;   /* NR_SENSITIVE, NR_INNER, NR_FSPATH */
    const char *reason;    /* NULL for Read */
} NetRule;

static const NetRule panos_rules[] = {
    { "SHow ...",                                    CMD_READ,     0,            NULL },
    { "SHow CONfig ...",                             CMD_READ,     NR_SENSITIVE, "reads stored secrets" },
    { "SCP EXPort ...",                              CMD_WRITE,    NR_SENSITIVE, "scp export: sends data off the box" },
    { "TEst SECurity-policy-match ...",              CMD_READ,     0,            NULL },
    { "TEst VPN ...",                                CMD_WRITE,    0,            "test vpn: starts negotiation" },
    { "REQuest RESTart ...",                         CMD_CRITICAL, 0,            "request restart: system action" },
    { "REQuest SYStem SOFTware {INFo|CHEck} ...",    CMD_READ,     0,            NULL },
    { "COMMit VALidate ...",                         CMD_READ,     0,            NULL },
    { "COMMit ...",                                  CMD_CRITICAL, 0,            "commit: applies config changes" },
    { "RUn ...",                                     CMD_READ,     NR_INNER,     NULL },
    { NULL, 0, 0, NULL }
};
```

- **Words** are matched in order, case-insensitively. The capitals of a word
  are its shortest accepted abbreviation, the Cisco documentation convention
  (`SHow` matches `sh`, `sho`, `show`; `REQuest` matches `req` upwards). That
  is rule 11 as data; the minimums are checked against the platform's verb
  list by a test, so a minimum that would be ambiguous fails the build.
- `...` matches any rest; `*` one word; `{A|B}` either; `@fs` a device
  filesystem word (`flash:`, `bootflash:`, ...); `@url` a remote URL or
  transfer keyword (`tftp:`, `scp:`, `tftp`, `sftp` ...).
- **The most specific match wins** (most literal words, then longest), not
  the first, so the table needs no ordering and a later row cannot be shadowed
  by an earlier one. A line no rule matches is Unknown.
- `NR_INNER` judges the rest of the line as a command of the same platform
  (`do`, `run`, `sudo <scope>`); `NR_SENSITIVE` sets the sensitive bit.
- The tests become table-driven: each row of sections 5 to 8 is one case, so
  this document and `tests/test_cmd_classify.c` say the same thing.
- What stays C: the shell floor, segmenting, the sensitive path scan, the
  Linux ruleset and anything that needs to look at values (PAN-OS `set
  deviceconfig system` paths can be patterns; Cisco `copy`'s "destination
  anywhere" is `copy ... {running-config|startup-config} ...`).

Moving to tables would be its own change, after the classification is
approved; it is offered here because the reference above is already most of
the data.

## Appendix B. Sources

- `src/core/cmd_classify.c` on `main` at `48d17cd9`: Cisco 8339-9278, AOS-CX
  9280-9528, ArubaOS 9530-9806, PAN-OS 9808-10212, AOS-S 10214-10390, FortiOS
  10914-11104, Unknown 11301-11476, device floor 11562-11858, segmenting
  11866-12091, session rule 12236-12284; `src/core/cmd_detect.c`.
- `docs/superpowers/specs/2026-09-11-command-classification-coverage.md` (the
  level definitions and the first device coverage).
- Vendor CLI references for the trains named at the top. Verb lists and
  behaviours are from those references and field practice, not checked on a
  live device for this document; the rows to check on a device before
  building are IOS `show ... > url` redirection, PAN-OS `clear vpn` syntax,
  AOS-CX checkpoint deletion syntax and AOS-S scheduled-reload cancel syntax.
