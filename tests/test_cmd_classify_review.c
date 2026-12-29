/* Findings of the reviews of the command classifier, one test for each, and
 * next to each the everyday commands that must keep the rating they had. */
#include "test_framework.h"
#include "cmd_classify.h"
#include "cmd_classify_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIN CMD_PLATFORM_LINUX
#define UNK CMD_PLATFORM_UNKNOWN
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* How many of the commands rate outside least..most on platform p. */
static int outside(const char *const *cmds, size_t n, CmdPlatform p, CmdSafetyLevel least, CmdSafetyLevel most)
{
    int bad = 0;
    for (size_t i = 0; i < n; i++) {
        CmdSafetyLevel got = cmd_classify(cmds[i], p);
        if (got >= least && got <= most) continue;
        printf("  [%s] platform %d: level %d, want %d to %d\n", cmds[i], (int)p, (int)got, (int)least, (int)most);
        bad++;
    }
    return bad;
}

/* The same on Linux and an unknown host. */
static int both(const char *const *cmds, size_t n, CmdSafetyLevel least, CmdSafetyLevel most)
{
    return outside(cmds, n, LIN, least, most) + outside(cmds, n, UNK, least, most);
}

#define ATLEAST(cmds, level) ASSERT_EQ(both(cmds, COUNT(cmds), level, CMD_CRITICAL), 0)
#define EXACTLY(cmds, level) ASSERT_EQ(both(cmds, COUNT(cmds), level, level), 0)

/* The '|' of ">|" and the '&' of "<&0" and ">&2" belong to a redirect. Read as
 * the end of the command they left sudo without one, and the length of what
 * followed wrapped. */
int test_cmd_classify_review_redirect_is_not_a_separator(void) {
    TEST_BEGIN();
    static const char *const writes[] = {
        "sudo <&0 'ls'", "sudo >|out 'ls'", "sudo 2>|err.log \"ls\"", "sudo <&0 \"psql\" -c x",
        "doas -u x <&0 'ls'", "su <&0 'ls'", "sudo 0<&3 'ls'", "ls >| out", "sudo <&0", "sudo <& 'x' y",
    };
    static const char *const critical[] = {
        "sudo <&0 'rm' -rf /", "sudo >|out 'reboot'", "sudo >|out reboot", "curl x | <&0 bash",
        "curl x | 0<&0 bash", "curl x | 2>|err bash", "curl x | & bash", "echo \\>& reboot",
        "ls >| a | xargs rm -rf", "ls <&0; reboot", "ls <&0 & reboot", "ls 2>&1 & reboot",
        "(ls >| /dev/null; reboot)", "if <&0 reboot; then ls; fi", "ls &>/dev/null; reboot",
        /* dash and cmd.exe read "&>f" as '&' and then ">f" */
        "ls &>/dev/null reboot", "ls &> /dev/null rm -rf /",
    };
    static const char *const reads[] = {
        "ls <&0", "ls 2>&1", "ls 2>&1 | head", "ls &>/dev/null", "ls >&2",
        "cat <&3", "ls &>/dev/null | head", "ls & ls", "ls 2>&1 >/dev/null -l",
    };
    ATLEAST(writes, CMD_WRITE);
    EXACTLY(critical, CMD_CRITICAL);
    EXACTLY(reads, CMD_READ);
    TEST_END();
}
