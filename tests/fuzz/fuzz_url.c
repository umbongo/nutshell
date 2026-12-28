/* libFuzzer target: the URL parser, the cleartext check and the escaping of a
 * tool card's Details. */
#include "net_guard.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static char out[NET_URL_MAX];
    static NetUrlParts parts;

    char *s = (char *)malloc(size + 1);
    if (!s) return 0;
    memcpy(s, data, size);
    s[size] = '\0';

    (void)net_url_parse(s, &parts);
    (void)net_url_cleartext_remote(s);
    (void)net_text_escape(s, size, out, sizeof out);
    free(s);
    return 0;
}
