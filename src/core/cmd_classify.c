/* src/core/cmd_classify.c -- The command safety classifier: the public entry
 * points, the platform names, and the top level, which splits a line into
 * segments and takes the worst. One segment is judged by cmd_classify_linux.c
 * or cmd_classify_device.c; the other parts are listed in
 * cmd_classify_internal.h. */
#include "cmd_classify.h"
#include "cmd_classify_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

_Thread_local int sens_cmd_rules = 0;
_Thread_local int sens_caret_ruleset = 0;   /* the Unknown ruleset: ^ is cmd's escape */

static _Thread_local int sens_core_depth = 0;   /* classify_core() nesting */
_Thread_local int class_for_cmd = 0;            /* the next classify_core() reads a line for cmd.exe */
static _Thread_local const char *sens_top_line = "";   /* the line of the outermost call */

/* ----- Platform names, labels and the dropdown order ----- */

/* "auto" is deliberately first: it is the default for a new profile and the
 * value every profile in an older config inherits. It is not a device family,
 * so it maps to CMD_PLATFORM_UNKNOWN -- a session that has not resolved what
 * it is talking to. */
typedef struct {
    const char   *name;   /* stable config token */
    const char   *label;  /* UI label */
    CmdPlatform   platform;
} PlatformChoice;

static const PlatformChoice platform_choices[] = {
    { "auto",        "Auto-detect",             CMD_PLATFORM_UNKNOWN },
    { "linux",       "Linux / Unix",            CMD_PLATFORM_LINUX },
    { "cisco-ios",   "Cisco IOS / IOS-XE",      CMD_PLATFORM_CISCO_IOS },
    { "cisco-nxos",  "Cisco NX-OS",             CMD_PLATFORM_CISCO_NXOS },
    { "cisco-asa",   "Cisco ASA",               CMD_PLATFORM_CISCO_ASA },
    { "hp-procurve", "HP ProCurve / ProVision", CMD_PLATFORM_HP_PROCURVE },
    { "hp-comware",  "HPE Comware / H3C",       CMD_PLATFORM_HP_COMWARE },
    { "aruba-cx",    "Aruba OS-CX",             CMD_PLATFORM_ARUBA_CX },
    { "aruba-os",    "ArubaOS (controller)",    CMD_PLATFORM_ARUBA_OS },
    { "panos",       "Palo Alto PAN-OS",        CMD_PLATFORM_PANOS },
    { "junos",       "Juniper Junos",           CMD_PLATFORM_JUNOS },
    { "fortios",     "Fortinet FortiOS",        CMD_PLATFORM_FORTIOS },
    { "vyos",        "VyOS",                    CMD_PLATFORM_VYOS },
    { "routeros",    "MikroTik RouterOS",       CMD_PLATFORM_MIKROTIK }
};

static const int platform_choice_n =
    (int)(sizeof(platform_choices) / sizeof(platform_choices[0]));

CmdPlatform cmd_platform_from_name(const char *name)
{
    if (!name || !name[0]) return CMD_PLATFORM_UNKNOWN;
    for (int i = 0; i < platform_choice_n; i++) {
        const char *n = platform_choices[i].name;
        size_t len = strlen(n);
        if (strlen(name) == len && ci_memcmp(name, n, len) == 0)
            return platform_choices[i].platform;
    }
    return CMD_PLATFORM_UNKNOWN;
}

const char *cmd_platform_name(CmdPlatform platform)
{
    /* Skip row 0 ("auto"): it shares CMD_PLATFORM_UNKNOWN with the unresolved
     * state, and "auto" is what an unresolved session should persist as. */
    if (platform == CMD_PLATFORM_UNKNOWN) return "auto";
    for (int i = 1; i < platform_choice_n; i++) {
        if (platform_choices[i].platform == platform)
            return platform_choices[i].name;
    }
    return "auto";
}

const char *cmd_platform_label(CmdPlatform platform)
{
    if (platform == CMD_PLATFORM_UNKNOWN) return "Auto-detect";
    for (int i = 1; i < platform_choice_n; i++) {
        if (platform_choices[i].platform == platform)
            return platform_choices[i].label;
    }
    return "Auto-detect";
}

int cmd_platform_choice_count(void)
{
    return platform_choice_n;
}

const char *cmd_platform_choice_name(int index)
{
    if (index < 0 || index >= platform_choice_n) return NULL;
    return platform_choices[index].name;
}

const char *cmd_platform_choice_label(int index)
{
    if (index < 0 || index >= platform_choice_n) return NULL;
    return platform_choices[index].label;
}

/* ----- Top-level command classification ----- */

/* The one classification pass. Returns the worst category across the
 * command's segments and, when mask_out is non-NULL, the set of every
 * category present -- see CMD_MASK_OF in the header for why the set
 * matters to the auto-approve gate. */
static CmdSafetyLevel classify_pass(const char *command, CmdPlatform platform,
                                    QuoteMode mode,
                                    char *reason_buf, size_t reason_buf_size,
                                    unsigned *mask_out)
{
    CmdSafetyLevel worst = CMD_READ;
    unsigned mask = 0;
    const char *p = command;
    const char *cmd_end = command + strlen(command);
    int is_pipe_target = 0;
    int in_construct = 0;       /* a construct that reads a pipe: 1 it opened, 2 its body too */
    int construct_base = 0;
    int outer_piped = seg_piped_in;
    QuoteScan qs;
    int saved_cmd_rules = sens_cmd_rules;
    int saved_caret = sens_caret_ruleset;
    int line_sends = sens_sends;
    int open_groups = 0, loading = 0;
    const char *pipeline = command;
    const char *first_seg = command + strspn(command, " \t");
    quote_scan_init(&qs, mode);
    tok_mode = mode;
    /* The command rules of the secret-read check belong to the Linux
     * reading of a line: LINUX, and UNKNOWN (auto, local PowerShell, cmd). */
    int linux_like = platform == CMD_PLATFORM_LINUX || platform == CMD_PLATFORM_UNKNOWN;
    sens_cmd_rules = linux_like;
    sens_caret_ruleset = (platform == CMD_PLATFORM_UNKNOWN);

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        const char *seg_start = p;
        const char *amp = NULL;                    /* the first "&>" */
        QuoteScan at_amp = qs;
        while (*p) {
            const char *here = p;
            /* Quoted or escaped characters never split; quote_step has
             * already moved p past them. */
            if (!quote_step(&qs, &p, cmd_end)) continue;
            p = here;
            {
                /* M1: every device platform uses | as a display filter,
                 * not a shell pipe -- only Linux splits on it (fixes F2).
                 * So does an unresolved platform, which is Linux plus an
                 * overlay: without the split, everything after the first
                 * '|' went unclassified ("cat x | sh" came out READ). */
                if (*p == '|' && linux_like) break;
                /* The '|' and '&' of a redirect (">|", "<&0", "2>&1",
                 * "&>/dev/null") never split. */
                const char *op = linux_like && (*p == '<' || *p == '>' || *p == '&')
                                     ? redirect_op_end(p, cmd_end) : NULL;
                if (op) {
                    if (*p == '&' && !amp) { amp = p; at_amp = qs; }
                    p = op;
                    continue;
                }
                if (*p == ';') break;
                if (*p == '&' && *(p+1) == '&') break;
                /* A lone '&' -- the background operator, and PowerShell's
                 * call operator, as in "& Remove-Item ..." -- is also a
                 * separator on Linux and an unresolved platform. Before
                 * this, next_token() treated a bare '&' as end-of-input, so
                 * an unsplit segment starting with '&' never reached a first
                 * token and classified READ: a call-operator launch of
                 * evil.exe, and a background "cat x" ahead of a
                 * destructive "rm -rf", both did (classifier holes v1.2.9
                 * audit). */
                if (*p == '&' && linux_like) break;
            }
            p++;
        }
        size_t seg_len = (size_t)(p - seg_start);
        if (!is_pipe_target) pipeline = seg_start;

        CmdSafetyLevel seg_level;
        /* a device's rules read the segment several times over */
        (void)class_spend(linux_like ? 80 + seg_len : 480 + 4 * seg_len);
        TokSpan outer_span = tok_span_set(seg_start, seg_len);

        seg_inner_mask = 0;
        seg_piped_in = outer_piped || is_pipe_target;
        int piped_secret = seg_piped_in && sens_phrase[0];
        /* An inner line can use what the outer one read. */
        int read_before = sens_core_depth > 1 || (seg_start != first_seg && sens_phrase[0]);
        sens_sends = 0;
        sens_login_begin();
        sens_flow_segment_begin();
        switch (platform) {
        case CMD_PLATFORM_CISCO_IOS:
            seg_level = classify_net_segment(&netrules_cisco_ios, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_CISCO_NXOS:
            seg_level = classify_net_segment(&netrules_cisco_nxos, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_CISCO_ASA:
            seg_level = classify_net_segment(&netrules_cisco_asa, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_ARUBA_CX:
            seg_level = classify_net_segment(&netrules_aruba_cx, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_ARUBA_OS:
            seg_level = classify_net_segment(&netrules_aruba_os, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_PANOS:
            seg_level = classify_net_segment(&netrules_panos, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_HP_PROCURVE:
            seg_level = classify_net_segment(&netrules_hp_procurve, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_HP_COMWARE:
            seg_level = classify_hp_comware_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_JUNOS:
            seg_level = classify_junos_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_FORTIOS:
            seg_level = classify_net_segment(&netrules_fortios, seg_start,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_VYOS:
            seg_level = classify_vyos_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_MIKROTIK:
            seg_level = classify_mikrotik_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_UNKNOWN:
            seg_level = classify_unknown_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        case CMD_PLATFORM_LINUX:
        default:
            seg_level = classify_linux_segment(seg_start, seg_len,
                            worst == CMD_READ ? reason_buf : NULL,
                            worst == CMD_READ ? reason_buf_size : 0);
            break;
        }

        /* Device-platform shell-metacharacter floor (see the comment
         * above device_shell_floor()): Linux and an unresolved platform
         * already get the full shell reading above, everything else gets
         * this minimum on top of whatever its own classifier decided.
         * Never lowers seg_level, and only supplies a reason when it is
         * the one raising the level and a reason has not already been
         * captured for this command (the same worst == CMD_READ gate the
         * per-platform calls above use). */
        if (platform != CMD_PLATFORM_LINUX && platform != CMD_PLATFORM_UNKNOWN) {
            char floor_reason[256];
            floor_reason[0] = '\0';
            CmdSafetyLevel floor = device_shell_floor(seg_start, seg_len, platform,
                            worst == CMD_READ ? floor_reason : NULL,
                            worst == CMD_READ ? sizeof floor_reason : 0);
            if (floor > seg_level) {
                seg_level = floor;
                if (worst == CMD_READ && reason_buf && reason_buf_size > 0 &&
                    floor_reason[0])
                    snprintf(reason_buf, reason_buf_size, "%s", floor_reason);
            }
        }

        /* Secret paths and variables, under every platform ruleset: this
         * runs for whichever classifier rated the segment, so a device
         * ruleset that returned early cannot hide a credentials read. It
         * runs after a phrase was found too: a UNC path further on still
         * makes the line ask. */
        sens_scan_text(seg_start, seg_len);
        if (!sens_phrase[0]) sens_config_display(platform, seg_start);
        int sends = sens_sends;
        int login_sends = sens_login_narrow(sends, sens_top_line, seg_start, seg_len, read_before);

        unsigned further_mask = 0;
        int groups_before = open_groups;
        if (sens_cmd_rules) {
            const SensSegment here = { sens_top_line, seg_start, seg_len, read_before,
                                       piped_secret, seg_piped_in,
                                       is_pipe_target ? pipeline : NULL, &open_groups, &loading };
            char flow_why[256];
            unsigned flow_mask = 0;
            CmdSafetyLevel flow_level = sens_flow_segment(&here, &flow_mask, flow_why, sizeof flow_why);
            further_mask = flow_mask;
            if (flow_level > seg_level) {
                seg_level = flow_level;
                if (worst == CMD_READ && reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%s", flow_why);
            }
        }

        /* "| (cat; bash)", "| while read x; do sh; done": the later commands
         * read the pipe as well */
        if (is_pipe_target && !in_construct && sens_cmd_rules &&
            pipe_opens_construct(seg_start, seg_start + seg_len)) {
            in_construct = 1;
            construct_base = groups_before;
        }
        if (is_pipe_target || in_construct) {
            CmdSafetyLevel pipe_level = scan_pipe_target(seg_start, seg_start + seg_len, in_construct);
            if (pipe_level > seg_level) seg_level = pipe_level;
        }
        if (in_construct && open_groups > construct_base) in_construct = 2;
        else if (in_construct == 2 && open_groups <= construct_base) in_construct = 0;
        /* "| & bash": the '&' splits, the pipe goes on */
        size_t filled = seg_len;
        while (filled > 0 && strchr(" \t", seg_start[filled - 1])) filled--;

        /* "bash <(cat a; curl x)": its first half does not say what it runs */
        const char *whole = linux_like && seg_level < CMD_CRITICAL ? fed_segment_end(seg_start, p, cmd_end) : p;
        if (whole > p) {
            char fed_why[256];
            CmdSafetyLevel fed = fed_segment_level(seg_start, (size_t)(whole - seg_start), fed_why, sizeof fed_why);
            if (fed > seg_level) {
                seg_level = fed;
                if (worst == CMD_READ && reason_buf && reason_buf_size > 0)
                    snprintf(reason_buf, reason_buf_size, "%s", fed_why);
            }
        }

        /* dash and cmd.exe read "ls &>f reboot" as "ls &" and ">f reboot", and so
         * on up to the next "&>" */
        while (amp) {
            const char *next = redirect_op_end(amp, p), *after = amp + 1, *ts;
            while (next < p) {
                const char *here = next, *op;
                if (!quote_step(&at_amp, &next, p)) continue;
                if (*here == '&') { next = here; break; }
                op = *here == '<' || *here == '>' ? redirect_op_end(here, p) : NULL;
                if (op) next = op;
            }
            size_t tl, n = (size_t)(next - after);
            if (next_token_to(&after, next, &ts, &tl) && ts[0] != '-') {
                char amp_why[256] = "";
                CmdSafetyLevel ran = classify_linux_segment(amp + 1, n, amp_why, sizeof amp_why);
                if (ran > seg_level) {
                    seg_level = ran;
                    if (worst == CMD_READ && reason_buf && reason_buf_size > 0)
                        snprintf(reason_buf, reason_buf_size, "%s", amp_why);
                }
            }
            amp = next < p ? next : NULL;
        }

        /* What an inner command line (sh -c, eval, watch, xargs) ran adds its
         * whole mask to the segment's. */
        unsigned wrapper_mask = seg_inner_mask | further_mask;

        {
            char sub_reason[256];
            unsigned sub_mask = 0;
            sub_reason[0] = '\0';
            CmdSafetyLevel sub = seg_substitution_level(seg_start, seg_len, platform,
                                                         &sub_mask, sub_reason,
                                                         sizeof sub_reason);
            tok_mode = mode; /* the inner classification ran its own passes */
            wrapper_mask |= sub_mask;
            if (sub > seg_level) {
                if (worst == CMD_READ && reason_buf && reason_buf_size > 0) {
                    if (sub_reason[0])
                        snprintf(reason_buf, reason_buf_size,
                                 "command substitution: runs a command the rules cannot see (%s)",
                                 sub_reason);
                    else
                        snprintf(reason_buf, reason_buf_size,
                                 "command substitution: runs a command the rules cannot see");
                }
                seg_level = sub;
            }
        }

        if (sends && seg_level < CMD_WRITE &&
            sens_send_reaches(login_sends, seg_start, seg_len, piped_secret)) {
            seg_level = CMD_WRITE;
            if (worst == CMD_READ && reason_buf && reason_buf_size > 0)
                snprintf(reason_buf, reason_buf_size, "%s", SENS_SENDS);
        }
        /* An outer command may hand its input to this one: "sh -c 'nc h 1'
         * < .env". */
        line_sends |= sends;

        tok_span_restore(outer_span);
        if (seg_level > worst) worst = seg_level;
        mask |= CMD_MASK_OF(seg_level) | wrapper_mask;
        /* No early-out on CRITICAL: every remaining segment still has
         * to contribute its bit to the mask. */

        is_pipe_target = (*p == '|' && *(p+1) != '|') || (is_pipe_target && filled == 0 && *p == '&');
        if (*p == '|' && *(p+1) == '|') p += 2;
        else if (*p == '|' && *(p+1) == '&') p += 2;   /* "|&": stderr+stdout pipe */
        else if (*p == '&' && *(p+1) == '&') p += 2;
        else if (*p) p++;
    }

    sens_cmd_rules = saved_cmd_rules;
    sens_caret_ruleset = saved_caret;
    sens_sends = line_sends;
    seg_piped_in = outer_piped;
    if (mask_out) *mask_out = mask ? mask : CMD_MASK_OF(CMD_READ);
    return worst;
}

/* The one classification entry point. Reads the command under the POSIX
 * quoting rules; if the PowerShell reading would activate different
 * metacharacters, or a quote or escape is left open, the command is
 * ambiguous -- see "Quoting model" above -- and the result is the worse of
 * both readings, never better than CMD_SENSITIVE. classify_core() adds a third,
 * cmd.exe's, for the line itself on an unresolved platform. */
static CmdSafetyLevel classify_core_body(const char *command, CmdPlatform platform,
                                         char *reason_buf, size_t reason_buf_size,
                                         unsigned *mask_out)
{
    if (!command || !command[0]) {
        if (reason_buf && reason_buf_size > 0)
            reason_buf[0] = '\0';
        if (mask_out) *mask_out = CMD_MASK_OF(CMD_READ);
        return CMD_READ;
    }

    QuoteMode saved_mode = tok_mode;
    unsigned mask_a = 0;
    CmdSafetyLevel level_a = classify_pass(command, platform, QMODE_POSIX,
                                           reason_buf, reason_buf_size, &mask_a);
    /* On an unresolved platform the command may reach PowerShell, which
     * also takes the typographic quotes as string delimiters: any of them
     * makes the quoting shell-dependent. When the two readings differ only
     * in where words split (an escaped blank, "My\ File"), both readings
     * are classified and the worse taken, without the SENSITIVE floor: the
     * segments are the same, only a flag could hide in one reading. */
    int typo = (platform == CMD_PLATFORM_UNKNOWN && has_typo_quote(command));
    int metas_agree = !typo && quoting_agrees(command, 0);
    if (metas_agree && quoting_agrees(command, 1)) {
        tok_mode = saved_mode;
        if (mask_out) *mask_out = mask_a;
        return level_a;
    }

    char reason_b[256];
    unsigned mask_b = 0;
    reason_b[0] = '\0';
    CmdSafetyLevel level_b = classify_pass(command, platform, QMODE_PWSH,
                                           reason_b, sizeof reason_b, &mask_b);
    tok_mode = saved_mode;
    CmdSafetyLevel worst = level_a;
    if (level_b > worst) {
        worst = level_b;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size, "%s", reason_b);
    }
    if (metas_agree) {
        if (mask_out) *mask_out = mask_a | mask_b;
        return worst;
    }
    if (worst < CMD_SENSITIVE) {
        worst = CMD_SENSITIVE;
        if (reason_buf && reason_buf_size > 0)
            snprintf(reason_buf, reason_buf_size,
                     "unbalanced or shell-dependent quoting");
    }
    if (mask_out) *mask_out = mask_a | mask_b | CMD_MASK_OF(CMD_SENSITIVE);
    return worst;
}

/* The class reason of a command above READ is never blank and never ends in a
 * bare prefix ("sh -c: "). The rules name their own reasons; this is the net
 * for a path that wrote none, or a prefix with nothing after it. It changes
 * no level. */
static void reason_finalize(const char *command, CmdSafetyLevel level,
                            char *reason_buf, size_t reason_buf_size)
{
    size_t n;
    if (!reason_buf || reason_buf_size == 0) return;
    n = strlen(reason_buf);
    /* Bare means ": " at the end (a prefix with nothing after it). A reason
     * whose last word ends in a colon because the COMMAND does ("bootflash:")
     * is left as it is. */
    if (n >= 2 && reason_buf[n - 1] == ' ' && reason_buf[n - 2] == ':') {
        while (n > 0 && (reason_buf[n - 1] == ' ' || reason_buf[n - 1] == ':')) n--;
        /* "<prefix>: " with nothing after it */
        char tmp[256];
        snprintf(tmp, sizeof tmp, "%.*s", (int)(n < sizeof tmp ? n : sizeof tmp - 1), reason_buf);
        snprintf(reason_buf, reason_buf_size,
                 "%s: the rules found nothing more specific to say", tmp);
        if (n == 0) reason_buf[0] = '\0';
    }
    if (level > CMD_READ && reason_buf[0] == '\0') {
        if (scan_redirects(command, strlen(command)) >= level)
            snprintf(reason_buf, reason_buf_size, "output redirection writes to a file");
        else if (level == CMD_SENSITIVE)
            snprintf(reason_buf, reason_buf_size, "no rule recognises this command line");
        else if (level == CMD_WRITE)
            snprintf(reason_buf, reason_buf_size, "a rule rates this command as changing state");
        else
            snprintf(reason_buf, reason_buf_size,
                     "a rule rates this command as able to cause an outage or data loss");
    }
}

CmdSafetyLevel classify_core(const char *command, CmdPlatform platform,
                                    char *reason_buf, size_t reason_buf_size,
                                    unsigned *mask_out)
{
    CmdSafetyLevel level;
    int for_cmd = class_for_cmd || sens_core_depth == 0;
    class_for_cmd = 0;
    if (reason_buf && reason_buf_size > 0) reason_buf[0] = '\0';
    if (sens_core_depth > 0 && class_spend(80)) {
        if (mask_out) *mask_out = CMD_MASK_OF(CMD_SENSITIVE);
        reason_finalize(command, CMD_SENSITIVE, reason_buf, reason_buf_size);
        return CMD_SENSITIVE;
    }
    if (sens_core_depth++ == 0) {   /* a top-level call */
        sens_in_subst = 0;
        sens_top_line = command ? command : "";
        sens_line_hands_on = command && sens_line_can_hand_on(command, strlen(command));
    }
    level = classify_core_body(command, platform, reason_buf, reason_buf_size, mask_out);
    if (command && for_cmd && platform == CMD_PLATFORM_UNKNOWN) {
        char why[256];
        unsigned more = 0;
        CmdSafetyLevel other = classify_cmd_exe(command, &more, why, sizeof why);
        if (mask_out) *mask_out |= more & ~CMD_MASK_OF(CMD_READ);
        if (other > level) {
            level = other;
            if (reason_buf && reason_buf_size > 0) snprintf(reason_buf, reason_buf_size, "%s", why);
        }
    }
    if (sens_core_depth == 1 && command) {
        sens_scan_extglob(command, strlen(command));
        sens_scan_assembled(command, strlen(command));
    }
    sens_core_depth--;
    if (command) reason_finalize(command, level, reason_buf, reason_buf_size);
    return level;
}

/* Classifies one spelling of the line (see classify_mask_top()). */
static unsigned classify_mask_one(const char *command, CmdPlatform platform,
                                  char *why, char *class_reason, size_t class_cap,
                                  CmdSafetyLevel *level_out)
{
    unsigned mask = CMD_MASK_OF(CMD_READ);
    sens_phrase[0] = '\0';
    sens_net_reset();
    sens_flow_reset();
    class_unread = 0;
    CmdSafetyLevel level = classify_core(command, platform, class_reason, class_cap, &mask);
    /* Names, sizes and public files: what the path rules marked by its name. */
    if (sens_phrase[0] && level <= CMD_SENSITIVE && !sens_net_any && !sens_net_unread && !sens_work_out &&
        (platform == CMD_PLATFORM_LINUX || platform == CMD_PLATFORM_UNKNOWN) && sens_line_harmless(command))
        sens_phrase[0] = '\0';
    const char *flow = sens_phrase[0] ? sens_flow_reason() : NULL;
    if (flow && level <= CMD_WRITE) {
        level = CMD_WRITE;
        mask |= CMD_MASK_OF(CMD_WRITE);
        if (class_reason && class_cap > 0) snprintf(class_reason, class_cap, "%s", flow);
    }
    if (class_work_out && level < CMD_CRITICAL) {       /* what was not rated could be anything */
        level = CMD_CRITICAL;
        mask |= CMD_MASK_OF(CMD_CRITICAL);
        if (class_reason && class_cap > 0)
            snprintf(class_reason, class_cap, "too many commands inside each other to rate each");
    }
    if (class_unread) sens_note(SENS_COMPLEX);
    if (sens_net_any || sens_net_unread || sens_work_out || class_unread) {
        /* Name the share as well, or a card that asks under Auto-approve
         * would not say why. */
        size_t used = strlen(sens_phrase);
        mask |= CMD_MASK_ASKS;
        if (!used)
            (void)sens_net_phrase_build(sens_phrase, sizeof sens_phrase);
        else if (sens_net_any && used + sizeof "; " SENS_NET_PREFIX <= sizeof sens_phrase)
            memcpy(sens_phrase + used, "; " SENS_NET_PREFIX, sizeof "; " SENS_NET_PREFIX);
    }
    if (sens_phrase[0]) {
        mask |= CMD_MASK_SECRETS;
        if (mask & CMD_MASK_OF(CMD_READ))
            mask = (mask & ~CMD_MASK_OF(CMD_READ)) | CMD_MASK_OF(CMD_SENSITIVE);
        if (level < CMD_SENSITIVE) {
            level = CMD_SENSITIVE;
            if (class_reason && class_cap > 0) snprintf(class_reason, class_cap, "%s", sens_phrase);
        }
        if (why && !why[0]) snprintf(why, CMD_REASON_MAX, "%s", sens_phrase);
    }
    if (level_out) *level_out = level;
    return mask;
}

/* Folds what `line` rates into *level and *mask; it never lowers them. */
static void classify_mask_also(const char *line, CmdPlatform platform, unsigned *mask, char *why,
                               char *class_reason, size_t class_cap, CmdSafetyLevel *level)
{
    char reason[256] = "", phrase[CMD_REASON_MAX] = "";
    CmdSafetyLevel other;
    unsigned more = classify_mask_one(line, platform, phrase, reason, sizeof reason, &other);
    *mask |= more & ~CMD_MASK_OF(CMD_READ);
    if (other > *level) {
        *level = other;
        if (class_reason && class_cap > 0) snprintf(class_reason, class_cap, "%s", reason);
    }
    if (why && !why[0]) snprintf(why, CMD_REASON_MAX, "%s", phrase);
}

/* Every entry point comes through here: it resets the secret-read phrase,
 * classifies, and, when any pass at any depth found a secret read, adds
 * CMD_MASK_SECRETS and lifts READ to SENSITIVE in the level and the mask (the
 * whole line's: which segment read the secret is not kept). `why`, when
 * non-NULL, receives the phrase if it is still empty; `level_out` the worst
 * class.
 *
 * In a shell the line is also read with its continued lines joined and its
 * $'...' text decoded, and its first line alone: the rules split a line at ';'
 * and '|', and see a line break as part of a word ("reboot<break>ls"). */
static unsigned classify_mask_top(const char *command, CmdPlatform platform,
                                  char *why, char *class_reason, size_t class_cap,
                                  CmdSafetyLevel *level_out)
{
    CmdSafetyLevel level = CMD_READ;
    sens_work_reset(command ? strlen(command) : 0);     /* one budget for every spelling */
    unsigned mask = classify_mask_one(command, platform, why, class_reason, class_cap, &level);
    if (command && (platform == CMD_PLATFORM_LINUX || platform == CMD_PLATFORM_UNKNOWN)) {
        char *spelled = shell_respelled(command, platform == CMD_PLATFORM_UNKNOWN);
        const char *line = spelled ? spelled : command;
        size_t first = shell_first_line(line);
        if (spelled) classify_mask_also(spelled, platform, &mask, why, class_reason, class_cap, &level);
        if (first) {
            char *one = (char *)malloc(first + 1);
            if (one) {
                memcpy(one, line, first);
                one[first] = '\0';
                classify_mask_also(one, platform, &mask, why, class_reason, class_cap, &level);
                free(one);
            } else {
                mask |= CMD_MASK_ASKS;
            }
        }
        free(spelled);
    }
    if (mask & CMD_MASK_SECRETS)       /* a secret read is at least SENSITIVE, in every reading */
        mask = (mask & ~CMD_MASK_OF(CMD_READ)) | CMD_MASK_OF(CMD_SENSITIVE);
    if (level_out) *level_out = level;
    return mask;
}

CmdSafetyLevel cmd_classify_ex(const char *command, CmdPlatform platform,
                                char *reason_buf, size_t reason_buf_size)
{
    CmdSafetyLevel level;
    (void)classify_mask_top(command, platform, NULL, reason_buf, reason_buf_size, &level);
    return level;
}

CmdSafetyLevel cmd_classify(const char *command, CmdPlatform platform)
{
    return cmd_classify_ex(command, platform, NULL, 0);
}

unsigned cmd_classify_mask(const char *command, CmdPlatform platform)
{
    return classify_mask_top(command, platform, NULL, NULL, 0, NULL);
}

/* ----- A session whose resolved platform host output has contradicted -----
 * CMD_PLATFORM_UNKNOWN is not a strictest ruleset: it is never looser than
 * Linux, but it is looser than every device ruleset somewhere (IOS's "copy
 * running-config startup-config" is CRITICAL under IOS and only SENSITIVE
 * under UNKNOWN; Junos's "file delete" CRITICAL against READ). So a
 * contradicted session keeps its resolved platform and is judged under BOTH
 * rulesets, taking the worse of the two -- never looser than either. */

static int session_needs_second_ruleset(CmdPlatform platform, int contradicted)
{
    return contradicted && platform != CMD_PLATFORM_UNKNOWN;
}

CmdSafetyLevel cmd_classify_session(const char *command, CmdPlatform platform,
                                    int contradicted)
{
    CmdSafetyLevel level = cmd_classify(command, platform);
    if (session_needs_second_ruleset(platform, contradicted)) {
        CmdSafetyLevel other = cmd_classify(command, CMD_PLATFORM_UNKNOWN);
        if (other > level) level = other;
    }
    return level;
}

unsigned cmd_classify_mask_session_ex(const char *command, CmdPlatform platform,
                                      int contradicted, char *reason, size_t reason_cap)
{
    char why[CMD_REASON_MAX];
    char cls[256];
    char cls2[256];
    CmdSafetyLevel lvl, lvl2;
    why[0] = '\0';
    cls[0] = '\0';
    cls2[0] = '\0';
    unsigned mask = classify_mask_top(command, platform, why, cls, sizeof cls, &lvl);
    if (session_needs_second_ruleset(platform, contradicted)) {
        mask |= classify_mask_top(command, CMD_PLATFORM_UNKNOWN, why, cls2, sizeof cls2, &lvl2);
        if (lvl2 > lvl) snprintf(cls, sizeof cls, "%s", cls2);
        /* one ruleset may know the display, the other call it a read */
        if (mask & CMD_MASK_SECRETS) mask &= ~CMD_MASK_OF(CMD_READ);
    }
    if (reason && reason_cap > 0)
        snprintf(reason, reason_cap, "%s", (mask & CMD_MASK_SECRETS) ? why : cls);
    return mask;
}

unsigned cmd_classify_mask_session(const char *command, CmdPlatform platform,
                                   int contradicted)
{
    return cmd_classify_mask_session_ex(command, platform, contradicted, NULL, 0);
}
