/* src/core/cmd_classify_internal.h
 *
 * What the files of the command classifier share. Private to cmd_classify.c and
 * cmd_classify_*.c: everything else includes cmd_classify.h.
 *
 * A function or table is described where it is defined. The _Thread_local
 * variables are the state of one classification: more than one thread may
 * classify at a time, so each must stay thread-local, here and at its one
 * definition. */
#ifndef NUTSHELL_CMD_CLASSIFY_INTERNAL_H
#define NUTSHELL_CMD_CLASSIFY_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include "cmd_classify.h"
#include "cmd_netrules.h"

/* ----- cmd_classify_token.c: words, tokens and the quoting model ----- */

typedef enum { QMODE_POSIX = 0, QMODE_PWSH = 1 } QuoteMode;

typedef struct {
    QuoteMode mode;
    int in_sq;
    int in_dq;
    int dangling;   /* an escape character was the last thing in the input */
} QuoteScan;

extern _Thread_local QuoteMode tok_mode;

int ci_memcmp(const char *a, const char *b, size_t n);
const char *strip_path(const char *tok, size_t len, size_t *out_len);
int tok_eq(const char *tok, size_t tlen, const char *lit);
int tok_prefix(const char *tok, size_t tlen, const char *prefix);
int tok_eq_ci(const char *tok, size_t tlen, const char *lit);
int tok_prefix_ci(const char *tok, size_t tlen, const char *prefix);
int tok_in_list(const char *tok, size_t tlen, const char *const *list);
int tok_has_prefix(const char *tok, size_t tlen, const char *const *list);
int seg_has_token_ci(const char *seg, size_t len, const char *lit);
int pwsh_typo_quote(const char *p, const char *end);
int has_typo_quote(const char *s);
void quote_scan_init(QuoteScan *qs, QuoteMode mode);
int quote_step(QuoteScan *qs, const char **pp, const char *end);
int is_shell_meta(char c);
int quoting_agrees(const char *command, int blanks);
/* Limits next_token() to seg..seg+len until tok_span_restore(). */
typedef struct { uintptr_t from, to; } TokSpan;
TokSpan tok_span_set(const char *seg, size_t len);
void tok_span_restore(TokSpan was);
const char *redirect_op_end(const char *p, const char *end);
int next_token(const char **p, const char **start, size_t *len);
int next_token_to(const char **p, const char *end, const char **start, size_t *len);
int tok_is_obscured_flag(const char *tok, size_t len);
size_t var_name_len(const char *p, const char *end);
int tok_has_active_expansion(const char *tok, size_t len);
int next_shell_word(const char **pp, const char *end,
                    char *out, size_t out_size, int *truncated,
                    const char **raw_start, const char **raw_end);
void tok_unquote(const char *ts, size_t tl, char *out, size_t out_size);
int word_has_quoting(const char *ts, size_t tl);
int word_is_plain(const char *w);

/* ----- cmd_classify_shell.c: substitutions, redirections and command-line wrappers ----- */

extern _Thread_local int sens_in_subst;
extern _Thread_local unsigned seg_inner_mask;

CmdSafetyLevel seg_substitution_level(const char *seg, size_t seg_len,
                                      CmdPlatform platform,
                                      unsigned *mask_out,
                                      char *reason, size_t reason_cap);
CmdSafetyLevel scan_redirects(const char *seg, size_t seg_len);
CmdSafetyLevel classify_quoted_line(const char *line, char *reason, size_t cap);
CmdSafetyLevel classify_cmd_line(const char *line, char *reason, size_t cap);
CmdSafetyLevel classify_line_for_cmd(const char *line, char *reason, size_t cap);
extern _Thread_local int class_for_cmd;
/* cmd_classify_winquote.c: what only cmd.exe would run of the line. The caller
 * folds *mask and the level into the line's. */
CmdSafetyLevel classify_cmd_exe(const char *line, unsigned *mask, char *why, size_t cap);
CmdSafetyLevel classify_joined_words(const char *scan, const char *seg_end, char *reason, size_t cap);
CmdSafetyLevel su_command_level(const char *p, const char *seg_end, char *reason, size_t cap);
int classify_line_wrapper(const char *base, size_t bl, const char *p,
                          const char *seg_end, CmdSafetyLevel *lvl,
                          char *reason, size_t cap);

/* ----- cmd_classify_pipe.c: what a pipe feeds ----- */

int tok_is_iex_or_invoke_expression(const char *tok, size_t len);
CmdSafetyLevel xargs_pipe_level(const char *p);
int pipe_opens_construct(const char *seg, const char *end);
CmdSafetyLevel scan_pipe_target(const char *seg, const char *end, int construct);

/* ----- cmd_classify_forms.c: forms of a reading command that write or run something ----- */

CmdSafetyLevel read_form_level(const char *cmd, size_t cl, const char *p, const char *end,
                               char *why, size_t cap);
CmdSafetyLevel classify_forms(const char *seg, size_t seg_len, CmdSafetyLevel rated,
                              char *why, size_t cap);
int is_package_dry_run(const char *cmd, size_t cl, const char *p, const char *end);

/* ----- cmd_classify_args.c: checks on the arguments of a Linux command ----- */

typedef struct {
    const char *name;   /* "--name" */
    int val;            /* LV_NONE, LV_OPT (only as "=value"), LV_REQ */
} LongOpt;

enum { LV_NONE = 0, LV_OPT = 1, LV_REQ = 2 };

typedef struct {
    const char *short_noval;   /* letters that take no value */
    const char *short_val;     /* letters whose value is the rest of the word or the next word */
    const char *short_optval;  /* letters whose optional value is the rest of the word */
    const char *short_write;   /* letters known to write: WRITE */
    int short_digits;          /* "-5" (a count) is allowed */
    const LongOpt *longs;      /* allowed long options, {NULL,0}-terminated */
    const char *const *long_write; /* long options known to write: exact or abbreviated -> WRITE */
    int long_no_separate;      /* LV_REQ values only as "--name=value" (git's revision options) */
} FlagSpec;

int flag_word(const FlagSpec *fs, const char *ts, size_t tl, const char **scan,
              CmdSafetyLevel *level, int *operands_only);
CmdSafetyLevel flag_scan(const FlagSpec *fs, const char *p, int *operands);
int sed_is_safe_long_flag(const char *tok, size_t len);
CmdSafetyLevel sed_script_level(const char *s);
int curl_value_is_devnull_or_dash(const char *v, size_t vlen);
int curl_method_is_safe(const char *v, size_t vlen);
int curl_header_is_login(const char *v);
int find_primary_is_allowed(const char *tok, size_t len, int *takes_value);
const char *sudo_skip_flags(const char *p, int doas);
int is_wrapper_cmd(const char *tok, size_t len);
const char *env_split_value(const char *ts, size_t tl);
int env_var_is_benign(const char *name, size_t len);
size_t assign_name_len(const char *ts, size_t tl);
const char *assign_in_word(const char *ts, size_t tl, size_t *nl, int plain);
int assign_in_text(const char *t0, size_t n, char *name, size_t cap);
int printf_word_opaque(const char *ts, size_t tl, int name);
int printf_word_is_format(const char *ts, size_t tl);
int printf_format_may_set(const char *ts, size_t tl);
size_t strip_line_continuations(const char *ts, size_t tl, char *out, size_t out_cap);
int wrapper_flag(const char *w, size_t wl, const char *ts, size_t tl,
                 int *takes, CmdSafetyLevel *lvl);

/* ----- cmd_classify_tables.c: the Linux command tables and the flag lists of the READ commands ----- */

/* Subcommand-sensitive: cmd + subcommand -> level */
typedef struct {
    const char *cmd;
    const char *subcmd;
    CmdSafetyLevel level;
} SubcmdRule;

/* ip subcommand + action rules (3-token sensitivity) */
typedef struct {
    const char *cmd;
    const char *sub1;
    const char *sub2;
    CmdSafetyLevel level;
} ThreeTokenRule;

typedef struct {
    const char *cmd;
    const FlagSpec *spec;
    int operands;   /* 0: any operand is fine; 1: any operand is WRITE */
} ReadCmdSpec;

extern const char *linux_critical_cmds[];
extern const char *linux_critical_prefixes[];
extern const char *linux_write_cmds[];

extern const SubcmdRule linux_subcmd_rules[];
extern const ThreeTokenRule linux_3token_rules[];
extern const char *linux_read_cmds[];
extern const char *const shell_grammar_words[];
extern const FlagSpec sort_spec;
extern const FlagSpec uniq_spec;
extern const FlagSpec less_spec;
extern const FlagSpec date_spec;
extern const FlagSpec route_spec;
extern const FlagSpec git_log_spec;
extern const FlagSpec git_status_spec;
extern const FlagSpec git_branch_spec;
extern const FlagSpec git_rev_parse_spec;
extern const FlagSpec git_ls_files_spec;
extern const FlagSpec git_blame_spec;
extern const ReadCmdSpec read_cmd_specs[];

/* ----- cmd_classify_db.c: the database CLIs ----- */

extern _Thread_local int seg_piped_in;

int is_db_cli(const char *tok, size_t len);
CmdSafetyLevel scan_db_cli_args(const char *base, size_t bl, const char *p,
                                const char *end, const char **why);

/* ----- cmd_classify_sens.c: secret reads: the phrase, the work budget, path and variable rules ----- */

/* sens_ and SENS_ name the secret-read code: what finds that a command shows
 * a secret and sets CMD_MASK_SECRETS. */

#define SENS_CRED "reads credentials"
#define SENS_HIST "reads shell history"
#define SENS_ENV  "reads the environment"
#define SENS_VAR  "reads a secret variable"
#define SENS_STORE "reads stored secrets"
#define SENS_CRON "reads the crontab"
#define SENS_NET_PREFIX CMD_PHRASE_NET_SHARE

#define SENS_COMPLEX CMD_PHRASE_TOO_COMPLEX

extern _Thread_local char sens_phrase[CMD_REASON_MAX];
extern _Thread_local int sens_work_out;
extern _Thread_local int class_unread;      /* a command is nested too deeply to rate */
extern _Thread_local int class_work_out;    /* commands inside the line were left unrated */
extern _Thread_local int sens_line_hands_on;

void sens_note(const char *phrase);
void sens_work_reset(size_t len);
int sens_spend(size_t units);
int class_spend(size_t units);
size_t class_work_spent(size_t *limit);
int sens_ci_eq(const char *a, size_t al, const char *lit);
int sens_ci_prefix(const char *a, size_t al, const char *lit);
int sens_name_is_secret(const char *n, size_t len);
int sens_name_is_secret_path(const char *n, size_t len);
int sens_var_in_word(const char *t, size_t n);
int sens_has_ci(const char *s, size_t n, const char *lit);
const char *sens_opaque_path_phrase(const char *w, size_t n);
const char *sens_scan_reading(const char *s, size_t n);
void sens_scan_extglob(const char *s, size_t n);
int sens_line_can_hand_on(const char *s, size_t n);
void sens_scan_text(const char *seg, size_t n);
int sens_text_names_file(const char *seg, size_t n);
int sens_line_harmless(const char *line);

/* ----- cmd_classify_sens_dirs.c: paths put together on the command line ----- */

void sens_scan_assembled(const char *line, size_t n);

/* ----- cmd_classify_sens_expand.c: what a shell makes of a word: ANSI-C text, braces, extglob, expansions ----- */

/* sens_normalise()'s `ansi` bits. */
#define SENS_ANSI 1
#define SENS_ANSI_NUL_CUT 2
#define SENS_ANSI_IN_DQ 4

/* A brace word is listed in full: its words up to SENS_ALT_LEN - 1 bytes
 * (the chat sends the classifier nothing longer), at most SENS_ALT_MAX of
 * them, at most SENS_BRACE_COMMAS + 1 alternatives in one group. Past any of
 * these the word is not listed and the line is marked. */
#define SENS_ALT_LEN 1024
#define SENS_ALT_MAX 64
#define SENS_BRACE_COMMAS 63

extern _Thread_local int sens_ansi_nul;

int sens_plain(const char *tok, size_t len, char *out, size_t cap);
char *shell_respelled(const char *line, int windows);
size_t shell_first_line(const char *line);
size_t sens_normalise(const char *seg, size_t n, char *out, int bs_sep, int bt_remove,
                      int ansi);
int sens_has_brace_list(const char *w, size_t n);
int sens_brace_expand(const char *w, size_t n, char (*out)[SENS_ALT_LEN], int cap,
                      int *cnt, int depth);
size_t sens_word_unescaped(const char *t, size_t n, char *out, size_t cap);
int sens_has_extglob(const char *s, size_t n);
size_t sens_extglob_reading(char *s, size_t n);

/* ----- cmd_classify_sens_unc.c: UNC paths ----- */

extern _Thread_local int sens_net_any;
extern _Thread_local int sens_net_unread;
extern _Thread_local int sens_net_stored;

void sens_net_reset(void);
int sens_net_phrase_build(char *out, size_t cap);
void sens_scan_unc(const char *seg, size_t n);

/* ----- cmd_classify_sens_cmds.c: the command rules of the secret reads, and sending a secret on ----- */

extern _Thread_local int sens_sends;

void sens_peel(const char **base, size_t *bl, const char **args);
void sens_command_rules(const char *base, size_t bl,
                        const char *args);
void sens_send_rule(const char *base, size_t bl, const char *args);
void sens_login_begin(void);
void sens_login_value(const char *s, size_t n);
void sens_login_refuse(void);
int sens_login_narrow(int sends, const char *line, const char *seg, size_t n, int read_before);
int sens_send_reaches(int sends, const char *seg, size_t n, int piped);
int sens_can_send(const char *word, size_t len);
int sens_sends_only_given(int sends);
int sens_text_has_secret(const char *s, size_t n);

/* ----- cmd_classify_sens_flow.c: the commands further into the line: a sender, a secret file read into a variable, and how each rates ----- */

#define SENS_SENDS "sends a secret to another host"
#define SENS_LOADS "loads a secret file into a variable"

typedef struct {
    const char *line;      /* the whole line, the outer one for a substitution */
    const char *seg;       /* the segment in the text it was split from ... */
    size_t n;              /* ... and its length */
    int read_before;       /* an earlier part of the line may have read a secret */
    int piped_secret;      /* a secret comes in through a pipe */
    int piped;             /* the segment reads a pipe, from the command ... */
    const char *pipeline;  /* ... that starts here; NULL when an outer line has it */
    int *open_groups;      /* "{", "(", then and do not closed yet, kept from segment to segment */
    int *loading;          /* a FLOW_VALUE_*: an assignment's value goes on in the next one */
} SensSegment;

#define COMMAND_NAME 64      /* a command's name with its folder and ".exe" off */

size_t command_word_name(const char *ts, size_t tl, int bs, char out[COMMAND_NAME]);
int command_word_wraps(const char *ts, size_t tl);
int pipe_word_interprets(const char *s, size_t n);
int container_option_takes(const char *ts, size_t tl);
/* cmd_classify_fed.c: what the simple command gives a shell to run, beside a
 * pipe. CMD_READ when that adds nothing. */
CmdSafetyLevel fed_segment_level(const char *seg, size_t n, char *why, size_t cap);
const char *fed_segment_end(const char *seg, const char *end, const char *line_end);
int ssh_option_takes(const char *ts, size_t tl);
void sens_flow_reset(void);
#define FLOW_JUDGED_MAX 16
typedef struct { uintptr_t at[FLOW_JUDGED_MAX]; int n; } FlowMarks;
/* What this segment's commands have noted so far. A look at another text takes
 * it, and puts it back afterwards. */
typedef struct { FlowMarks judged, read; int sends; unsigned mask; } FlowNotes;
FlowNotes sens_flow_notes(void);
void sens_flow_notes_restore(const FlowNotes *n);
/* The same with what the whole line has noted: for a text that is only asked for
 * its level. */
typedef struct {
    FlowNotes flow;
    unsigned found;
    int net_any, net_unread, net_stored, unread;
    char phrase[CMD_REASON_MAX];
} LineNotes;
void sens_line_notes(LineNotes *n);
void sens_line_notes_restore(const LineNotes *n);
void sens_flow_segment_begin(void);
void sens_flow_judged(const char *word);
void sens_flow_line_read(const char *word);
void sens_flow_unread(const char *s, size_t n);
CmdSafetyLevel sens_flow_segment(const SensSegment *g, unsigned *mask, char *why, size_t cap);
const char *sens_flow_reason(void);

/* ----- cmd_classify_linux.c: one segment under the Linux rules ----- */

CmdSafetyLevel classify_linux_segment(const char *seg, size_t seg_len,
                                      char *reason_buf, size_t reason_buf_size);

/* ----- cmd_classify_device.c: one segment under every other platform, and the device floor ----- */

CmdSafetyLevel classify_net_segment(const NetRuleset *rules, const char *seg,
                                    char *reason_buf, size_t reason_buf_size);
void sens_config_display(CmdPlatform platform, const char *seg);
CmdSafetyLevel classify_hp_comware_segment(const char *seg, size_t seg_len,
                                           char *reason_buf, size_t reason_buf_size);
CmdSafetyLevel classify_junos_segment(const char *seg, size_t seg_len,
                                      char *reason_buf, size_t reason_buf_size);
CmdSafetyLevel classify_vyos_segment(const char *seg, size_t seg_len,
                                     char *reason_buf, size_t reason_buf_size);
CmdSafetyLevel classify_mikrotik_segment(const char *seg, size_t seg_len,
                                         char *reason_buf, size_t reason_buf_size);
CmdSafetyLevel classify_unknown_segment(const char *seg, size_t seg_len,
                                        char *reason_buf, size_t reason_buf_size);
CmdSafetyLevel device_shell_floor(const char *seg, size_t seg_len, CmdPlatform platform,
                                  char *reason_buf, size_t reason_buf_size);

/* ----- cmd_classify.c: the top level ----- */

extern _Thread_local int sens_cmd_rules;
extern _Thread_local int sens_caret_ruleset;

CmdSafetyLevel classify_core(const char *command, CmdPlatform platform,
                             char *reason_buf, size_t reason_buf_size,
                             unsigned *mask_out);

#endif /* NUTSHELL_CMD_CLASSIFY_INTERNAL_H */
