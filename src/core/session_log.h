/* src/core/session_log.h -- writing a session's output to its log file: the
 * one helper the SSH, telnet and local shell transports share. */
#ifndef NUTSHELL_CORE_SESSION_LOG_H
#define NUTSHELL_CORE_SESSION_LOG_H

#include "string_utils.h"
#include <stddef.h>
#include <stdio.h>

/* What is kept between two writes to one session log. All zero = no log yet.
 * The file itself belongs to the caller, who opens and closes it. */
typedef struct {
    FILE        *file;      /* the log the rest of this belongs to */
    long         end;       /* ftell() after the last write to it */
    AnsiStripper strip;
    int          failed;    /* a write or flush to it has failed */
} SessionLog;

/* Append output as it arrived from the session, escape sequences removed, and
 * flush. A sequence cut between two calls is removed all the same. The state
 * starts clean for another log: a different FILE, a position that is not where
 * the last write left it (the FILE's address reused by a reopened log), or a
 * call with f == NULL (logging is off). sl == NULL takes `data` as whole.
 *
 * A write or flush that fails (a full disk) is remembered and said once per log
 * in the debug log as log.write.fail, under the session's id `sid`, with the
 * errno and nothing else. Writing goes on: space may come back. */
void session_log_write(SessionLog *sl, FILE *f, unsigned sid,
                       const char *data, size_t len);

/* The same for text that is not part of the session's stream (a local echo):
 * it is stripped by itself and leaves the stream's state alone. */
void session_log_write_aside(SessionLog *sl, FILE *f, unsigned sid,
                             const char *data, size_t len);

/* 1 once a write or flush to the current log has failed (a full disk). */
int session_log_failed(const SessionLog *sl);

#endif
