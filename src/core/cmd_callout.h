/* src/core/cmd_callout.h
 *
 * The words the approval card and the details popup print for a command that
 * exposes secrets. The text alone; it decides nothing about what runs. */
#ifndef NUTSHELL_CMD_CALLOUT_H
#define NUTSHELL_CMD_CALLOUT_H

#include <stddef.h>
#include "cmd_classify.h"

/* Room for the longest lead and a whole CMD_REASON_MAX phrase. */
#define CMD_CALLOUT_MAX 112
/* Room for the call-out and the sentence cmd_callout_detail() adds. */
#define CMD_CALLOUT_DETAIL_MAX 192

/* The row's call-out, from the classifier's mask and its phrase:
 *   "Exposes secrets: reads credentials"
 *   "Exposes secrets: your Windows sign-in; opens a network share: host"
 *   "May expose secrets: too complex to check for secret reads"
 * "" when the mask has no CMD_MASK_SENSITIVE. Cut on a UTF-8 boundary to fit.
 * Returns the length written. NULL-safe. */
size_t cmd_callout_text(unsigned mask, const char *phrase, char *buf, size_t cap);

/* Bytes of the lead, colon included ("Exposes secrets:"): the part the card
 * never cuts. 0 for "" and NULL. */
size_t cmd_callout_lead_len(const char *callout);

/* What the details popup says: the call-out, then where the output goes. ""
 * for an empty call-out. */
size_t cmd_callout_detail(const char *callout, char *buf, size_t cap);

#endif
