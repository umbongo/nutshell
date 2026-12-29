/* Commands that ran something, or changed something, under a rating that did
 * not say so, one test for each kind of hole, and next to each the everyday
 * commands that must keep the rating they had. */
#include "test_framework.h"
#include "cmd_classify.h"
#include <stdio.h>
#include <string.h>

#define LIN CMD_PLATFORM_LINUX
#define UNK CMD_PLATFORM_UNKNOWN
#define BAD(got, want) ((got) != (want))
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* How many of the commands rate below `least` on Linux or an unknown host. */
static int below(const char *const *cmds, size_t n, CmdSafetyLevel least)
{
    static const CmdPlatform both[] = { LIN, UNK };
    int bad = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t k = 0; k < COUNT(both); k++) {
            CmdSafetyLevel got = cmd_classify(cmds[i], both[k]);
            if (got >= least) continue;
            printf("  [%s] platform %d: level %d, want at least %d\n", cmds[i], (int)both[k],
                   (int)got, (int)least);
            bad++;
        }
    return bad;
}

/* How many of the commands are not rated exactly `want` on platform p. */
static int off(const char *const *cmds, size_t n, CmdPlatform p, CmdSafetyLevel want)
{
    int bad = 0;
    for (size_t i = 0; i < n; i++) {
        CmdSafetyLevel got = cmd_classify(cmds[i], p);
        if (!BAD(got, want)) continue;
        printf("  [%s] platform %d: level %d, want %d\n", cmds[i], (int)p, (int)got, (int)want);
        bad++;
    }
    return bad;
}

/* bash 5.3 runs the command in "${ cmd; }" and "${| cmd; }", in double quotes
 * and here-documents too, and "$(...)" or a backtick inside "${...}" runs even
 * between single quotes there. */
int test_cmd_classify_holes_brace_substitution(void) {
    TEST_BEGIN();
    static const char *const critical[] = {
        "echo \"${ reboot; }\"", "echo \"${| reboot; }\"", "echo \"${\treboot; }\"",
        "echo \"${\nreboot; }\"", "ls \"${ rm x; }\"", "echo ${ reboot; }", "echo ${| reboot; }",
        "echo ${a['$(reboot)']}", "echo ${a['`reboot`']}", "echo \"${x:-'$(reboot)'}\"",
        "echo \"a ${ echo }; reboot; }\"", "echo \"${ { ls; }; reboot; }\"",
        "echo \"${ (ls); reboot; }\"", "echo \"${ if true; then ls; fi; reboot; }\"",
        "echo \"${ echo {; reboot; }\"", "echo \"${ echo ${x:-;}; reboot; }\"",
        "cat <<< \"${ reboot; }\"", "cat <<EOF\n${ reboot; }\nEOF",
        "cat <<EOF\nit's ${ reboot; }\nEOF", "cat <<EOF\nit's $(reboot)\nEOF",
        "echo \"${ echo ${ reboot; }; }\"", "cat a.txt | grep \"${ reboot; }\"",
        "cat =(reboot)", "echo (reboot)",
    };
    static const char *const asks[] = {
        "echo \"${ ls; }\"", "echo \"${x@P}\"", "echo ${a[0]@P}", "echo ${(e)x}",
        "echo \"${ foo; }\"", "echo ${",
    };
    static const char *const reads[] = {
        "echo ${#a}", "echo \"${x:-y}\"", "echo ${x%.txt}", "ls ${HOME}", "echo \"${PATH//:/ }\"",
        "echo ${arr[@]}", "echo ${x:-'a b'}", "echo 'a ${ b }'", "echo '${|x}'", "echo \"a (b) c\"",
        "cat a.txt | grep \"${x}\"", "echo \"${x:-don't}\"",
    };
    ASSERT_EQ(below(critical, COUNT(critical), CMD_CRITICAL), 0);
    ASSERT_EQ(below(asks, COUNT(asks), CMD_SENSITIVE), 0);
    ASSERT_EQ(off(reads, COUNT(reads), LIN, CMD_READ), 0);
    ASSERT_EQ(off(reads, COUNT(reads), UNK, CMD_READ), 0);
    /* the secret rules read the inner command too */
    ASSERT_TRUE(cmd_classify_mask("echo \"${ cat .env; }\"", LIN) & CMD_MASK_SECRETS);
    ASSERT_TRUE(cmd_classify_mask("echo \"${ env; }\"", LIN) & CMD_MASK_SECRETS);
    ASSERT_TRUE(cmd_classify("ssh h \"${ cat .env; }\"", LIN) >= CMD_WRITE);
    TEST_END();
}
