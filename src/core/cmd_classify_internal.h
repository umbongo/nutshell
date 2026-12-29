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

/* ----- cmd_classify_shell.c: substitutions, redirections, pipe targets and command-line wrappers ----- */

extern _Thread_local int sens_in_subst;
extern _Thread_local unsigned seg_inner_mask;

CmdSafetyLevel seg_substitution_level(const char *seg, size_t seg_len,
                                      CmdPlatform platform,
                                      unsigned *mask_out,
                                      char *reason, size_t reason_cap);
CmdSafetyLevel scan_redirects(const char *seg, size_t seg_len);
int tok_is_iex_or_invoke_expression(const char *tok, size_t len);
CmdSafetyLevel scan_pipe_target(const char *seg);
int classify_line_wrapper(const char *base, size_t bl, const char *p,
                          const char *seg_end, CmdSafetyLevel *lvl,
                          char *reason, size_t cap);

/* ----- cmd_classify.c: the Linux command tables and the flag lists of the READ commands ----- */

extern const char *linux_critical_cmds[];

/* ----- cmd_classify.c: the top level ----- */

CmdSafetyLevel classify_core(const char *command, CmdPlatform platform,
                             char *reason_buf, size_t reason_buf_size,
                             unsigned *mask_out);

#endif /* NUTSHELL_CMD_CLASSIFY_INTERNAL_H */
