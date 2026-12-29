/* src/core/cmd_secret_rules.h
 *
 * Word patterns for commands that print secrets, in the pattern language of
 * cmd_netrules.h. The tables are static const, compiled into the exe.
 * cmd_classify_sens_cmds.c and cmd_classify_device.c split the words and decide
 * what a match means. */
#ifndef NUTSHELL_CMD_SECRET_RULES_H
#define NUTSHELL_CMD_SECRET_RULES_H

#include <stddef.h>
#include "cmd_classify.h"
#include "cmd_netrules.h"

/* 1 when the line is a device command that displays the configuration, for
 * the platforms with no rule table of their own (Comware, Junos, VyOS,
 * RouterOS) and for a session whose platform is not known yet. The table
 * platforms carry NR_SECRETS on their rows instead; 0 for them and for
 * Linux. */
int cmd_secret_config_display(CmdPlatform platform, const NetWord *words, size_t n);

/* 1 when a rule of cmd_secret_command_phrase(), or of cmd_secret_sender(),
 * starts with this command word: a cheap test before the arguments are read. */
int cmd_secret_command_known(const char *word, size_t len);
int cmd_secret_sender_known(const char *word, size_t len);

/* What a Linux, PowerShell or cmd command line reveals ("reads stored
 * secrets"), or NULL. words[0] is the command without its path or ".exe";
 * the words carry no quotes and no backslashes. */
const char *cmd_secret_command_phrase(const NetWord *words, size_t n);

/* What a request to this URL gets when it is the metadata service of a cloud
 * and the path names a token or credentials, or NULL. */
const char *cmd_secret_metadata_url(const NetWord *w);

/* 1 when the command prints one access token or one password and nothing else
 * ("gh auth token", "pass show ci/github", "cat ~/.vault-token"), words as for
 * cmd_secret_command_phrase(). In doubt 0: a private key, a file of passwords
 * and a dump of the environment are not tokens. */
int cmd_secret_prints_one_token(const NetWord *words, size_t n);

/* 1 when the command sends what it is given (its input, or its arguments) to
 * another host: curl, nc, mail, a DNS lookup, a cloud upload. ssh, scp and
 * sftp are not here: their key options name secrets they do not send. */
int cmd_secret_sender(const NetWord *words, size_t n);

/* 1 when a file of this name holds credentials: the names cmd_classify_sens.c
 * does not spell out itself. `prev` is the directory before it (NULL when there
 * is none); `last` is 1 for the last component of the path. */
int cmd_secret_file(const char *prev, size_t prev_len, const char *name, size_t len, int last);

/* 1 when a file of this name says that it holds passwords, tokens or keys: a
 * word such as "passwords" and the extension of a text or a table
 * ("my-passwords.csv", "api_key.txt"), not "tokenizer.c" or
 * "password_reset.html". With `shown` the word before it shows files (cat,
 * head, "<"), and a name without an extension counts too ("credentials",
 * "deploy_key"), as does a glob for one ("pass*"): elsewhere those are words
 * like any other ("kubectl get secrets"). */
int cmd_secret_named(const char *name, size_t len, int shown);

#endif
