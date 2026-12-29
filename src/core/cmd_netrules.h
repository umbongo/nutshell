/* src/core/cmd_netrules.h
 *
 * Rule tables for the network-device CLIs, and the matcher that reads them.
 * The design is appendix A of
 * docs/superpowers/specs/2026-12-21-network-cli-classification.md.
 *
 * A rule is a word pattern, a level, flags and a reason. The tables are
 * static const arrays compiled into the exe (cmd_netrules_<vendor>.c);
 * nothing is read from disk. cmd_classify_device.c splits a segment into words
 * and calls netrules_classify().
 *
 * Pattern language. Elements are separated by one space and matched against
 * the line's words in order, ignoring case:
 *
 *   show          the word, spelled in full
 *   CONFigure     the word, or a prefix of it at least as long as its
 *                 capitals ("conf", "confi", ... "configure"); a word with no
 *                 capitals has no abbreviation
 *   show*         any word that starts with "show"
 *   *             any one word
 *   {a|B*|@fs}    one word that matches any of the alternatives
 *   @fs           a word that starts with a device filesystem name (flash:)
 *   @url          a remote URL or transfer keyword (tftp:, scp://h/f, sftp)
 *   @cfg          a file that holds a configuration: any name of the running
 *                 or startup configuration, or a name ending in ".cfg"
 *   $word         the destination: the last word that is not a trailing
 *                 option ("vrf X", "/noconfirm"). Only as the last element.
 *                 $config is any name of the running or startup
 *                 configuration, $url the same as $@url
 *   ...           any number of words, also none
 *
 * A pattern that does not end in "..." or a $ element must match the whole
 * line: "SHUTdown" does not match "shutdown now".
 *
 * Which rule wins. The most specific match, whatever the order of the table:
 * the one with the most word elements other than "*", then the one with the
 * most word elements of any kind, then the worst level, then the first row. */
#ifndef NUTSHELL_CMD_NETRULES_H
#define NUTSHELL_CMD_NETRULES_H

#include <stddef.h>
#include "cmd_classify.h"

/* The words matched by the final "..." are a command of the same platform
 * ("do ..."): judge that. When there are none the rule does not match. The
 * row's own level is not used, and its reason only by NR_INNER_FLOOR_W, for
 * the floor. */
#define NR_INNER         0x01u
/* As NR_INNER, and never lower than Write: the line stores the command to run
 * later. */
#define NR_INNER_FLOOR_W 0x02u
/* The command reveals credentials, keys or hashes: it prints them, sends them
 * off the box or takes the mask off them. Sets CMD_MASK_SENSITIVE. The row's
 * reason is what the approval card prints after "Exposes secrets:", so it is a
 * plain phrase that fits CMD_REASON_MAX, with no placeholder. */
#define NR_SENSITIVE     0x04u
/* The first word matched after a "..." decides by its position: of the
 * matching rules that carry this flag, only those whose word comes earliest
 * on the line compete. For verbs whose subcommand can follow any number of
 * words ("execute ha ... manage" against "execute ha ... failover"), where
 * a later argument must not outrank the subcommand. */
#define NR_FIRST         0x08u

typedef struct {
    const char *pattern;
    unsigned char level;   /* CmdSafetyLevel */
    unsigned char flags;   /* NR_* */
    /* NULL: none given. {1} to {9} is that word of the line as typed, {+} the
     * first word matched after a "...". Behind an NR_INNER row the count
     * starts at the inner command: {1} of "do reload" is "reload". */
    const char *reason;
} NetRule;

/* One platform's rules. A line none of them matches is judged by `parent`
 * (NX-OS and ASA fall through to IOS); with no parent left it is CMD_UNKNOWN
 * with the reason `unknown_reason`. */
typedef struct NetRuleset {
    const NetRule *rules;             /* ends at a NULL pattern */
    const struct NetRuleset *parent;
    const char *unknown_reason;       /* needed only where parent is NULL */
} NetRuleset;

/* A word of the line as typed: not NUL-terminated, quotes still in it. */
typedef struct {
    const char *s;
    size_t len;
} NetWord;

extern const NetRuleset netrules_cisco_ios;
extern const NetRuleset netrules_cisco_nxos;
extern const NetRuleset netrules_cisco_asa;
extern const NetRuleset netrules_aruba_cx;
extern const NetRuleset netrules_aruba_os;
extern const NetRuleset netrules_hp_procurve;
extern const NetRuleset netrules_panos;
extern const NetRuleset netrules_fortios;

/* The level of a line, given as its words. No words is CMD_READ. `reason` (may
 * be NULL) is written only when the deciding rule gives one; otherwise it is
 * left as it was. *secret (may be NULL) is set to the reason of the first rule
 * that took part and carries NR_SENSITIVE, else to NULL.
 *
 * A command behind an NR_INNER rule is judged by the whole ruleset and, where
 * there is one, by the parent alone; the stricter wins, the parent on a tie. */
CmdSafetyLevel netrules_classify(const NetRuleset *rs, const NetWord *words, size_t n,
                                 char *reason, size_t reason_size, const char **secret);

/* 1 when the word starts with a device filesystem name ("flash:x"). */
int netrules_is_fs_word(const char *s, size_t len);

/* 1 when `pattern` alone matches the words. */
int netrules_match(const char *pattern, const NetWord *words, size_t n);

/* 1 when `pattern` is well formed; the tests hold every table row to it. */
int netrules_pattern_ok(const char *pattern);

#endif
