/* src/core/cmd_classify.h */
#ifndef NUTSHELL_CMD_CLASSIFY_H
#define NUTSHELL_CMD_CLASSIFY_H

#include <stddef.h>

typedef enum {
    CMD_READ      = 0, /* Provably read-only: matched an explicit read rule */
    /* Two kinds of command: those that expose secrets (CMD_MASK_SECRETS below),
     * and those Nutshell cannot identify (unknown commands: no rule claimed
     * them, so they could be anything). Gated like a write: "I don't recognise
     * this" is not a promise that it only reads. Called Unknown before
     * v1.3.57. */
    CMD_SENSITIVE = 1,
    CMD_WRITE     = 2, /* Modifies state, requires permit_write */
    CMD_CRITICAL  = 3  /* Can cause outage/data loss, requires permit_write + visual warning */
} CmdSafetyLevel;

typedef enum {
    CMD_PLATFORM_LINUX,
    CMD_PLATFORM_CISCO_IOS,
    CMD_PLATFORM_CISCO_NXOS,
    CMD_PLATFORM_CISCO_ASA,
    CMD_PLATFORM_ARUBA_CX,
    CMD_PLATFORM_ARUBA_OS,
    CMD_PLATFORM_PANOS,
    CMD_PLATFORM_HP_PROCURVE,
    CMD_PLATFORM_HP_COMWARE,
    CMD_PLATFORM_JUNOS,
    CMD_PLATFORM_FORTIOS,
    CMD_PLATFORM_VYOS,
    CMD_PLATFORM_MIKROTIK,
    /* Not a device family: the platform of a session that has not been told
     * what it is talking to, and whose banner has not resolved it. Classifies
     * as Linux plus an overlay of network verbs that are destructive on some
     * CLI and are not Linux commands at all. Appended last so the values above
     * keep their numbers. */
    CMD_PLATFORM_UNKNOWN
} CmdPlatform;

/* Classify a single command string.
 * Returns CMD_READ for NULL or empty input.
 * For pipelines/semicolons, returns the highest risk level across all segments. */
CmdSafetyLevel cmd_classify(const char *command, CmdPlatform platform);

/* Classify with detail: fills reason buffer with human-readable explanation.
 * reason_buf may be NULL. Returns safety level. */
CmdSafetyLevel cmd_classify_ex(const char *command, CmdPlatform platform,
                                char *reason_buf, size_t reason_buf_size);

/* The set of categories a command's segments span, as a bitmask.
 *
 * cmd_classify() returns the single worst category, which is what the
 * approval card shows. That is not enough to decide auto-approval: the
 * permitted sets are not nested (a "safe and write" mode deliberately
 * excludes SENSITIVE), so a pipeline of {SENSITIVE, WRITE} must not pass a
 * write-permitting mode just because WRITE is its maximum. The mask keeps
 * every segment's category so the gate can test the whole set. */
#define CMD_MASK_OF(level) (1u << (unsigned)(level))
unsigned cmd_classify_mask(const char *command, CmdPlatform platform);

/* Classification for an AI session, which is what every caller that judges
 * a session's commands must use. `platform` is the session's resolved
 * platform (CMD_PLATFORM_UNKNOWN while unresolved); `contradicted` is its
 * sticky flag, set once host output has disagreed with that platform (see
 * cmd_detect.h). Not contradicted: exactly cmd_classify()/_mask(). Once
 * contradicted, the command is classified under both `platform` and
 * CMD_PLATFORM_UNKNOWN and the worse wins -- the higher level, and the union
 * of the two category masks -- because neither ruleset is uniformly the
 * stricter one: UNKNOWN covers Linux, but each device ruleset has commands
 * it rates above UNKNOWN. The result is never looser than either. */
CmdSafetyLevel cmd_classify_session(const char *command, CmdPlatform platform,
                                    int contradicted);
unsigned cmd_classify_mask_session(const char *command, CmdPlatform platform,
                                   int contradicted);

/* Two bits beside the class bits. Neither is a class.
 *
 * CMD_MASK_SECRETS: running the command reveals secrets. It is recognised as
 * reading credentials, stored secrets, the environment or shell history, as
 * displaying a device's configuration, as sending any of those off a device,
 * or as opening a UNC path. Such a command is at least CMD_SENSITIVE, in the
 * level and in the mask (SENSITIVE takes the place of READ). The bit itself is
 * information, not a gate: the approval card prints "Exposes secrets" from it,
 * and Auto-approve goes by the level alone (maintainer, 2026-12-29). Best
 * effort: a read the rules do not recognise is not flagged.
 *
 * CMD_MASK_ASKS: the command is never run unattended, whatever the policy. It
 * is set for a UNC path (\\host\share, //host/share: Windows sends the user's
 * NTLM hash to the host it names), and for a line too long to search for one.
 * Always with CMD_MASK_SECRETS. */
#define CMD_MASK_SECRETS (1u << 4)
#define CMD_MASK_ASKS    (1u << 5)
#define CMD_REASON_MAX 64
/* How the phrases of CMD_MASK_ASKS begin: cmd_callout.c words these rows
 * differently from "Exposes secrets". */
#define CMD_PHRASE_NET_SHARE   "opens a network share"
#define CMD_PHRASE_TOO_COMPLEX "too complex to check for secret reads"
#define CMD_PHRASE_TOO_MANY    "too many arguments to check"
/* The one length a class reason is kept at, end to end (ApprovalEntry, the chat
 * item, CmdRunRow and the details popup), NUL included. A longer reason is cut
 * on a UTF-8 boundary with "…" (utf8_cut_copy()). The classifier itself may
 * produce more (nested wrappers); its buffers are sized separately. */
#define CMD_CLASS_REASON_MAX 128

/* cmd_classify_mask_session() plus the "why". When CMD_MASK_SECRETS is set,
 * `reason` gets the first secrets phrase in token order, bare ("reads
 * credentials", "reads shell history", "reads the environment", "reads a
 * secret variable", "reads stored secrets", "reads the crontab", "opens a
 * network share: <host>[, <host>]" with each host cut from its head when long),
 * never a wrapper's prefix; otherwise it gets the class reason. `reason` may be NULL.
 * The path and variable rules apply under every platform ruleset; the command
 * rules (printenv, history, kubectl get secret, ...) only under LINUX and
 * UNKNOWN. The returned mask is exactly cmd_classify_mask_session()'s. */
unsigned cmd_classify_mask_session_ex(const char *command, CmdPlatform platform,
                                      int contradicted, char *reason, size_t reason_cap);

/* Config-token and UI-label mappings for the platform setting.
 * cmd_platform_from_name() maps an unrecognised or NULL name -- and the
 * "auto" token, which means "no override, detect it" -- to
 * CMD_PLATFORM_UNKNOWN, which is the correct state for a session awaiting
 * detection. cmd_platform_name() returns the stable config token. */
CmdPlatform cmd_platform_from_name(const char *name);
const char *cmd_platform_name(CmdPlatform platform);
const char *cmd_platform_label(CmdPlatform platform);

/* Number of entries in the platform dropdown, "Auto-detect" included, and the
 * config token / label for dropdown row `index`. Returns NULL out of range. */
int         cmd_platform_choice_count(void);
const char *cmd_platform_choice_name(int index);
const char *cmd_platform_choice_label(int index);

#endif /* NUTSHELL_CMD_CLASSIFY_H */
