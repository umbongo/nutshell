/* src/core/cmd_classify_forms.c -- Forms of a reading command that write or
 * run something, beyond the flags in the tables: the script blocks PowerShell
 * runs for an argument, sort's "/o" on Windows, the options of the tools whose
 * subcommand decides ("rpm -qa --pipe", "docker ps -H"), curl's schemes, and
 * which dry runs are one. classify_linux_segment() takes the worse of its own
 * level and the one found here. */
#include "cmd_classify_internal.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static CmdSafetyLevel form_says(CmdSafetyLevel level, const char *text, char *why, size_t cap)
{
    if (why && cap > 0) snprintf(why, cap, "%s", text);
    return level;
}

static int form_is(const char *w, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (tok_eq_ci(w, n, list[i])) return 1;
    return 0;
}

/* ----- Script blocks ----- */

/* 1 when the text of a "{...}" is data to every shell: "{a,b}" and "{1..3}"
 * (PowerShell cannot parse the first and runs nothing for the second), "{}",
 * "{0}", a Go template's "{{.Name}}" and a JSON path's "{.items[*].x}". */
static int block_is_inert(const char *s, size_t n)
{
    int comma = 0, range = 0, digits = 1;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (strchr(" \t\r\n;|&()<>$'\"`", c)) return 0;
        if (c == ',') comma = 1;
        if (c == '.' && i + 1 < n && s[i + 1] == '.') range = 1;
        if (!isdigit(c)) digits = 0;
    }
    return digits || comma || range || s[0] == '{' ||
           (n > 1 && s[0] == '.' && (isalpha((unsigned char)s[1]) || s[1] == '['));
}

/* 1 when an argument has a script block. A command that PowerShell does not
 * have itself gets the block as text, so there a single word in braces ("find
 * -name {x}") is no block; two words and more never are such text. */
static int has_script_block(const char *p, const char *end, int cmdlet)
{
    QuoteScan qs;
    const char *start = p;
    quote_scan_init(&qs, tok_mode);
    while (p < end) {
        const char *here = p;
        if (!quote_step(&qs, &p, end) || *here != '{') continue;
        char before = here > start ? here[-1] : ' ';
        if (before == '$') continue;                                 /* "${x}" */
        int depth = 1, blank = 0;
        const char *q = p;
        for (; q < end; q++) {
            if (*q == '{') depth++;
            if (*q == '}' && --depth == 0) break;
            if (*q == ' ' || *q == '\t' || *q == ';' || *q == '|') blank = 1;
        }
        size_t n = (size_t)(q - p);
        /* one word in "@{u}" and in curl's "%{http_code}" is no command either */
        if (!block_is_inert(p, n) && (blank || (cmdlet && before != '@' && before != '%'))) return 1;
        p = q < end ? q + 1 : end;
    }
    return 0;
}

/* sort.exe writes its result to the file after "/o", "/ou" ... "/output". */
static int sort_writes(const char *p, const char *end)
{
    char w[64];
    const char *rs, *re;
    int trunc = 0;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        size_t n = 0;
        for (size_t i = 0; w[i]; i++)
            if (w[i] != '^' && w[i] != '"') w[n++] = w[i];
        w[n] = '\0';
        if (n < 2 || w[0] != '/') continue;
        size_t l = 1;
        while (isalpha((unsigned char)w[l])) l++;
        if ((!w[l] || w[l] == ':') && l > 1 && l <= 7 && ci_memcmp(w + 1, "output", l - 1) == 0) return 1;
    }
    return 0;
}

/* ----- The options of a reading subcommand ----- */

/* Names are separated by blanks; one that ends in '=' takes a value, in the
 * same word or the next one. An option that only names the server to ask, or
 * the login for it, is a network read like the others and stays Read. */
typedef struct {
    const char *cmd;
    const char *subs;       /* the subcommands this row is for, NULL: any */
    const char *letters;    /* short options without a value */
    const char *valued;     /* short options with one */
    const char *longs;
    const char *writes;     /* options known to write or to run something */
} OptionRule;

static const char apt_longs[] =
    "--installed --upgradable --upgradeable --all-versions --names-only --full --quiet --verbose "
    "--manual-installed --no-all-versions --all-names --help --version";
static const char dnf_longs[] =
    "--quiet --assumeyes --verbose --installed --available --updates --upgrades --all --recent "
    "--obsoletes --extras --showduplicates --enabled --disabled --enablerepo= --disablerepo= --repo= "
    "--repoid= --cacheonly --refresh --color= --releasever= --exclude= --excludepkgs= --best --nobest "
    "--allowerasing --nogpgcheck --noplugins --debuglevel= --errorlevel= --forcearch= --security --bugfix "
    "--newpackage --autoremove --help --version";
static const char zypper_longs[] =
    "--non-interactive --quiet --verbose --installed-only --uninstalled-only --not-installed-only "
    "--details --match-exact --match-words --match-substrings --provides --requires --recommends "
    "--supplements --conflicts --obsoletes --suggests --type= --repo= --sort-by-name --sort-by-repo "
    "--case-sensitive --file-list --name --search-descriptions --uri --priority --refresh --service "
    "--alias --sort-by-uri --sort-by-alias --sort-by-priority --show-enabled-only --help --no-refresh";
static const char pip_longs[] =
    "--outdated --uptodate --editable --local --user --path= --pre --format= --not-required "
    "--exclude-editable --include-editable --verbose --quiet --files --all --exclude= --no-color "
    "--disable-pip-version-check --no-input --help --version --no-python-version-warning";
static const char rpm_longs[] =
    "--qf= --queryformat= --last --changelog --changes --scripts --provides --requires --conflicts "
    "--obsoletes --recommends --suggests --supplements --enhances --all --file --package --group --info "
    "--list --state --docfiles --configfiles --artifactfiles --licensefiles --dump --triggers "
    "--triggerscripts --filetriggers --filetriggerscripts --whatprovides --whatrequires --whatconflicts "
    "--whatobsoletes --whatrecommends --whatsuggests --whatsupplements --whatenhances --nodigest "
    "--nosignature --nomanifest --noghost --noconfig --noartifact --verbose --quiet --querytags --xml --json "
    "--filesbypkg --fileclass --filecolor --fileprovide --filerequire --filecaps --hdrid= --pkgid= "
    "--tid= --querybynumber= --triggeredby= --ftswalk --qfn --query --help --version --deploops --basedon";

#define KUBE_SERVER \
    " --context= --cluster= --user= --server= --token= --as= --as-group= --as-uid= --as-user-extra= " \
    "--username= --password= --kubeconfig= --kuberc= --certificate-authority= --client-certificate= " \
    "--client-key= --insecure-skip-tls-verify --tls-server-name= --request-timeout= " \
    "--match-server-version --disable-compression --vmodule= --v= --namespace= --warnings-as-errors"
#define KUBE_WRITES "--profile --profile-output --log-file --log-dir --log_file --log_dir"

static const OptionRule option_rules[] = {
    { "systemctl", NULL, "alqr", "tnopPsHM",
      "--host= --machine= "
      "--full --no-pager --all --type= --lines= --output= --property= --state= --quiet --user --system "
      "--failed --value --plain --no-legend --legend= --reverse --after --before --recursive "
      "--with-dependencies --show-types --no-ask-password --what= --timestamp= --job-mode= --help --version",
      NULL },
    { "docker", "logs", "ft", "nH",
      "--follow --tail= --timestamps --since= --until= --details --host= --context= --help", NULL },
    { "docker", "ps images inspect stats", "aqls", "fnHc",
      "--all --quiet --filter= --format= --no-trunc --last= --latest --size --digests --tree --type= "
      "--no-stream --host= --context= --help", NULL },
    { "kubectl", "logs", "fpiAh", "nclsv",
      "--follow --tail= --since= --since-time= --container= --all-containers --all-pods --previous "
      "--timestamps --prefix --limit-bytes= --max-log-requests= --pod-running-timeout= --ignore-errors "
      "--selector= --help" KUBE_SERVER, KUBE_WRITES },
    { "kubectl", NULL, "Awh", "nolLfvs",
      "--all-namespaces --output= --selector= --watch --watch-only --field-selector= "
      "--sort-by= --show-labels --no-headers --label-columns= --ignore-not-found --show-kind "
      "--show-managed-fields --filename= --recursive --chunk-size= --template= "
      "--allow-missing-template-keys --output-watch-events --server-print --subresource= --raw= "
      "--containers --sum --show-capacity --use-protocol-buffers --client --short "
      "--namespaced --verbs= --api-group= --cached --categories= --api-version= --show-events --help" KUBE_SERVER,
      KUBE_WRITES },
    { "helm", NULL, "aAdqrh", "nofml",
      "--kube-apiserver= --kube-token= --kube-as-user= --kube-as-group= --kube-ca-file= --kubeconfig= "
      "--kube-insecure-skip-tls-verify --kube-tls-server-name= "
      "--namespace= --all-namespaces --all --output= --filter= --max= --date --reverse --short "
      "--selector= --offset= --revision= --show-desc --show-resources --template= --kube-context= "
      "--deployed --failed --pending --superseded --uninstalled --uninstalling --debug --no-headers "
      "--time-format= --help", NULL },
    { "nft", NULL, "ansjyptuSNThe", "", "--handle --numeric --stateless --json --terse --echo --guid --help "
      "--numeric-priority --numeric-protocol --numeric-time --reversedns --service --check",
      "-f -i -D -I -o --file --interactive --define --includepath --optimize" },
    { "firewall-cmd", NULL, "q", "", "--zone= --policy= --permanent --quiet --state --list-all --list-all-zones --help",
      "--" },
    { "apt", NULL, "anfqiv", "", apt_longs, NULL },
    { "dnf", NULL, "qyvCb46", "xde", dnf_longs, NULL },
    { "yum", NULL, "qyvCb", "xdeR", dnf_longs, NULL },
    { "zypper", "lr repos", "anpPuUdErNsv", "", zypper_longs, "-e --export" },
    { "zypper", NULL, "niusxdvCfqN", "trc", zypper_longs, NULL },
    { "apk", NULL, "adeLPRrstvwWqi", "",
      "--all --description --installed --contents --provides --depends --rdepends --replaces --size "
      "--triggers --webpage --who-owns --install-if --rinstall-if --license --quiet --verbose --no-network "
      "--help", NULL },
    { "snap", NULL, "", "", "--all --color= --unicode= --help", NULL },
    { "flatpak", NULL, "dav", "", "--show-details --all --app --runtime --user --system --columns= --arch= "
      "--installation= --app-runtime= --verbose --help", NULL },
    { "pip", "freeze", "lqvh", "r", pip_longs, "--log --log-file" },
    { "pip", NULL, "oueflvqh", "", pip_longs, "--log --log-file" },
    { "pip3", "freeze", "lqvh", "r", pip_longs, "--log --log-file" },
    { "pip3", NULL, "oueflvqh", "", pip_longs, "--log --log-file" },
    { "npm", NULL, "aglph", "", "--all --global --json --long --parseable --depth= --production --prod --dev "
      "--development --only= --omit= --include= --link --unicode --workspaces --workspace= --prefix= --registry= "
      "--loglevel= --silent --no-color --help", NULL },
    { "rpm", NULL, "qafgpilscdvLRhP", "", rpm_longs,
      "--pipe --eval --load --macros --rcfile --predefine --define --undefine -E -D" },
    { "pacman", NULL, "Qcdegiklmnopqstuv", "",
      "--query --changelog --deps --explicit --groups --info --check --list --foreign --native --owns= "
      "--file= --quiet --search= --unrequired --upgrades --verbose --color= --noconfirm",
      "-S -R -U -T -D -y -w --sync --remove --upgrade --database --refresh" },
    { "dpkg", NULL, "lLS", "", "--list --listfiles --search --no-pager",
      "--pre-invoke --post-invoke --status-logger --log" },
    { NULL, NULL, NULL, NULL, NULL, NULL }
};

/* 1 when the blank-separated list has the name; *value is set when it stands
 * there with a '='. With abbrev a longer entry counts too. */
static int names_have(const char *list, const char *w, size_t n, int abbrev, int *value)
{
    if (!list) return 0;
    while (*list) {
        size_t l = strcspn(list, " ");
        size_t bare = l > 0 && list[l - 1] == '=' ? l - 1 : l;
        if ((bare == n || (abbrev && n > 2 && n < bare)) && memcmp(list, w, n) == 0) {
            if (value) *value = bare < l;
            return 1;
        }
        list += l;
        while (*list == ' ') list++;
    }
    return 0;
}

/* A "--pipe CMD" or "--eval '%(CMD)'" of rpm: what the command rates alone,
 * and never less than a write. */
static CmdSafetyLevel hook_level(const char *value)
{
    char line[512];
    const char *open = strstr(value, "%(");
    CmdSafetyLevel worst = CMD_WRITE;
    for (const char *from = open ? open + 2 : value; from; from = open ? open + 2 : NULL) {
        size_t n = 0;
        int depth = 1;
        while (from[n] && !(open && from[n] == ')' && --depth == 0)) depth += from[n++] == '(';
        if (n >= sizeof line) return CMD_CRITICAL;                 /* too long to read */
        memcpy(line, from, n);
        line[n] = '\0';
        CmdSafetyLevel level = classify_quoted_line(line, NULL, 0);
        if (level > worst) worst = level;
        open = open ? strstr(from + n, "%(") : NULL;
    }
    return worst;
}

/* A macro of rpm, rpmbuild or rpmspec that runs a command, wherever it stands:
 * "rpm --eval '%(CMD)'", "--define 'x %(CMD)'". */
static CmdSafetyLevel rpm_macro_level(const char *p, const char *end)
{
    char w[512];
    const char *rs, *re;
    int trunc = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        if (!strstr(w, "%(")) continue;
        CmdSafetyLevel l = trunc ? CMD_CRITICAL : hook_level(w);
        if (l > level) level = l;
    }
    return level;
}

/* A word that the shell makes may be an option or a subcommand that nobody can
 * see in the line. MADE_LIST: from text that stands there ("{-Z,}", "-{Db,i}",
 * "${x:--Z}") with an option in it, or, with `any`, whatever it says; MADE_VAR:
 * from a variable alone ("$x"), which without quotes may be several words. */
typedef enum { MADE_NOT, MADE_LIST, MADE_VAR } WordMade;

static WordMade word_made(const char *rs, const char *re, int any)
{
    const char *p = rs;
    while (p < re && (*p == '"' || *p == '-')) p++;
    if (p >= re || !tok_has_active_expansion(rs, (size_t)(re - rs))) return MADE_NOT;
    int dash = memchr(rs, '-', (size_t)(re - rs)) != NULL;
    if (*p == '{') return any || dash ? MADE_LIST : MADE_NOT;
    if (*p != '$') return MADE_NOT;
    if (p + 1 < re && p[1] == '{') {
        const char *q = p + 2;
        q += var_name_len(q, re);
        if (q < re && *q != '}' && strchr(":-=+", *q)) {            /* "${x:-text}" */
            q += *q == ':';
            q += strspn(q, "-=+") > 0;
            while (q < re && strchr("'\"\\", *q)) q++;
            return any || (q < re && (*q == '-' || *q == '$')) ? MADE_LIST : MADE_NOT;
        }
    }
    return MADE_VAR;
}

/* 1 when an option of the row's command changes something or runs a program.
 * kubectl and pip have some that only write a log. */
static int options_act(const OptionRule *r)
{
    return r->writes && !names_have(r->writes, "--log-file", 10, 0, NULL);
}

/* "{--server=x,-A}" makes options: 1 when the rule knows each of them. */
static int brace_options_known(const OptionRule *r, const char *w)
{
    for (const char *s = strpbrk(w, "{,"); s && s[1]; s = strpbrk(s + 1, "{,")) {
        size_t n = strcspn(s + 1, ",=}");
        if (s[1] != '-') continue;
        if (s[2] == '-' ? !names_have(r->longs, s + 1, n, 0, NULL)
                        : n != 2 || (!strchr(r->letters, s[2]) && !strchr(r->valued, s[2]))) return 0;
    }
    return 1;
}

static CmdSafetyLevel options_level(const OptionRule *r, const char *p, const char *end)
{
    CmdSafetyLevel level = CMD_READ;
    char w[512];
    const char *rs, *re;
    int trunc = 0;
    int wrote_all = r->writes && strcmp(r->writes, "--") == 0;       /* every other option acts */
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        size_t n = strlen(w);
        CmdSafetyLevel unknown = wrote_all ? CMD_WRITE : CMD_SENSITIVE, found = CMD_READ;
        int value = 0;
        /* an option the shell makes: $'--pipe', {--pipe,reboot} */
        if ((*rs == '$' && (rs[1] == '\'' || rs[1] == '"')) ||
            (*rs == '{' && !brace_options_known(r, w))) {
            if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;
            continue;
        }
        if (*rs != '{' && *rs != '-') {
            WordMade made = word_made(rs, re, 0);
            if ((made == MADE_LIST || (made == MADE_VAR && options_act(r))) && level < CMD_SENSITIVE)
                level = CMD_SENSITIVE;
        }
        if (sens_caret_ruleset && w[0] == '-' && strpbrk(w, "^%")) {    /* cmd: "--pi^pe" */
            char plain[sizeof w];
            n = sens_word_unescaped(w, n, plain, sizeof plain);
            memcpy(w, plain, n + 1);
        }
        if (n < 2 || w[0] != '-') continue;
        for (char *b = w; (b = strchr(b, '{')) != NULL; b++)          /* "--serve{r..r}" */
            if (b[1] && b[2] == '.' && b[3] == '.' && b[4] == b[1] && b[5] == '}') {
                *b = b[1];
                memmove(b + 1, b + 6, strlen(b + 6) + 1);
                n -= 5;
            }
        if (strcmp(w, "--") == 0) break;
        char *eq = strchr(w, '=');
        if (w[1] == '-') {
            size_t nl = eq ? (size_t)(eq - w) : n;
            if (names_have(r->longs, w, nl, 0, &value)) {
                if (value && !eq) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
                continue;
            }
            found = !wrote_all && names_have(r->writes, w, nl, 1, NULL) ? CMD_WRITE : unknown;
            if (found == CMD_WRITE && !wrote_all) {
                char v[512] = "";
                const char *look = p;
                if (eq) snprintf(v, sizeof v, "%s", eq + 1);
                else (void)next_shell_word(&look, end, v, sizeof v, &trunc, &rs, &re);
                if (v[0]) found = hook_level(v);
            }
        } else {
            for (size_t i = 1; i < n; i++) {
                char dash[3] = { '-', w[i], '\0' };
                if (names_have(r->writes, dash, 2, 0, NULL)) {
                    const char *look = p;
                    char v[512] = "";
                    if (i + 1 < n) snprintf(v, sizeof v, "%s", w + i + 1);
                    else (void)next_shell_word(&look, end, v, sizeof v, &trunc, &rs, &re);
                    found = strstr(v, "%(") ? hook_level(v) : CMD_WRITE;
                    break;
                }
                if (strchr(r->valued, w[i])) {
                    if (i + 1 == n) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
                    break;
                }

                if (!strchr(r->letters, w[i]) && !isdigit((unsigned char)w[i])) { found = unknown; break; }
            }
        }
        if (found > level) level = found;
    }
    return level;
}

/* ----- The forms ----- */

/* terraform's options have one dash. */
static CmdSafetyLevel terraform_level(const char *p, const char *end)
{
    static const char known[] = "-json -raw -no-color -state -no-tests -test-directory -help";
    char w[256];
    const char *rs, *re;
    int trunc = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        const char *o = w[0] == '-' && w[1] == '-' ? w + 1 : w;
        if (word_made(rs, re, 0) == MADE_LIST) level = CMD_SENSITIVE;
        if (o[0] == '-' && o[1] && !names_have(known, o, strcspn(o, "="), 0, NULL)) level = CMD_SENSITIVE;
    }
    return level;
}

/* iptables -L and -S: only the display options. -Z zeroes the counters. */
static CmdSafetyLevel iptables_level(const char *p, const char *end)
{
    char w[128];
    const char *rs, *re;
    int trunc = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        if (*rs != '-' && word_made(rs, re, 0) != MADE_NOT) level = CMD_SENSITIVE;
        if (w[0] != '-' || !w[1]) continue;
        if (w[1] == '-') {
            if (names_have("--numeric --verbose --exact --line-numbers --list --list-rules --wait --ipv4 --ipv6",
                           w, strcspn(w, "="), 1, NULL)) continue;
            if (!names_have("--table", w, strcspn(w, "="), 1, NULL)) return CMD_WRITE;
            if (!strchr(w, '=')) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            continue;
        }
        if (w[1] == 't') {
            if (!w[2]) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            continue;
        }
        size_t ok = strspn(w + 1, "LSnvxw46");
        if (w[1 + ok] == 't' && !w[2 + ok])
            (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
        else if (w[1 + ok]) return CMD_WRITE;
    }
    return level;
}

/* nft joins its arguments to one script: "nft list ruleset ';' flush ruleset". */
static int nft_goes_on(const char *p, const char *end)
{
    char w[512];
    const char *rs, *re;
    int trunc = 0;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re))
        if (strpbrk(w, ";\n")) return 1;
    return 0;
}

/* ifconfig shows one interface, or all; more words set something, and "down"
 * drops the interface. */
static CmdSafetyLevel ifconfig_level(const char *p, const char *end)
{
    char w[128];
    const char *rs, *re;
    int trunc = 0, operands = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        if (!operands && names_have("-a -l -s -v -m -L -C -u -d -r --help --version --all --short", w, strlen(w), 0, NULL))
            continue;
        if (tok_eq(rs, (size_t)(re - rs), "down")) return CMD_CRITICAL;
        operands++;
        if (word_made(rs, re, 1) == MADE_LIST || (*rs == '$' && word_made(rs, re, 1) == MADE_VAR)) {
            if (level < CMD_SENSITIVE) level = CMD_SENSITIVE;                  /* "$x" may be "eth0 down" */
            if (operands == 1) continue;
        }
        if (operands == 1 && w[0] != '-') continue;
        if (operands == 2 && (strcmp(w, "inet") == 0 || strcmp(w, "inet6") == 0)) continue;
        level = CMD_WRITE;
    }
    return level;
}

static CmdSafetyLevel timedatectl_level(const char *p, const char *end)
{
    char w[128];
    const char *rs, *re;
    int trunc = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        if (w[0] == '-') {
            if (names_have("-a -l --all --value --monitor --no-pager --no-ask-password --help --version -h --full",
                           w, strlen(w), 0, NULL) || tok_prefix(w, strlen(w), "--property=") ||
                tok_prefix(w, strlen(w), "--host=") || tok_prefix(w, strlen(w), "--machine=")) continue;
            size_t at = 1 + strcspn(w + 1, "pPHM");
            if (w[1] != '-' && strspn(w + 1, "alh") >= at - 1 && w[at]) {
                if (!w[at + 1]) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            } else if (names_have("--property --host --machine", w, strlen(w), 0, NULL)) {
                (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            } else if (level < CMD_SENSITIVE) {
                level = CMD_SENSITIVE;
            }
            continue;
        }
        if (names_have("status show list-timezones timesync-status show-timesync", w, strlen(w), 0, NULL))
            continue;
        return CMD_WRITE;
    }
    return level;
}

/* curl reads with http, https, ftp and ftps. gopher, dict, telnet, smtp, mqtt
 * and tftp send what the URL says to any port; another scheme, a list of them
 * and a host whose name makes curl choose one ("dict.org") ask. */
static CmdSafetyLevel curl_scheme_level(const char *p, const char *end)
{
    static const char *const reads[] = { "http", "https", "ftp", "ftps", NULL };
    static const char *const sends[] = {
        "gopher", "gophers", "dict", "telnet", "smtp", "smtps", "mqtt", "mqtts", "tftp", NULL
    };
    static const char *const guessed[] = { "dict.", "ldap.", "imap.", "smtp.", "pop3.", "gopher.", NULL };
    char w[512];
    const char *rs, *re;
    int trunc = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        const char *u = w;
        if (w[0] == '-' && w[1] == '-') {
            if (names_have("--proxy --preproxy --referer --user-agent --header --user --proxy-user --write-out "
                           "--cookie --resolve --connect-to --noproxy --data --data-raw --json --socks5",
                           w, strlen(w), 0, NULL))
                (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            if (!tok_prefix(w, strlen(w), "--url=")) continue;
            u = w + 6;
        } else if (w[0] == '-') {
            /* the first letter that takes a value takes the rest or the next word */
            size_t at = 1 + strcspn(w + 1, "oTdFcDXHbwAemxuErCUKzyYtQP");
            if (w[at] && !w[at + 1]) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
            continue;
        }
        u += strspn(u, " \t<");
        size_t n = 0;
        while (isalnum((unsigned char)u[n]) || (n > 0 && strchr("+-.", u[n]) && u[n])) n++;
        CmdSafetyLevel found = CMD_READ;
        if (n > 0 && u[n] == ':' && u[n + 1] == '/') {
            found = form_is(u, n, reads) ? CMD_READ : form_is(u, n, sends) ? CMD_WRITE : CMD_SENSITIVE;
        } else {
            const char *sep = strstr(u, "://");
            const char *glob = strpbrk(u, "{[");
            if (sep && glob && glob < sep) found = CMD_SENSITIVE;
            for (int i = 0; guessed[i]; i++)
                if (tok_prefix_ci(u, strlen(u), guessed[i])) found = CMD_SENSITIVE;
        }
        if (found > level) level = found;
    }
    return level;
}

/* lsof -Db, -Dr and -Du write its device cache file. */
static CmdSafetyLevel lsof_level(const char *p, const char *end)
{
    char w[128];
    const char *rs, *re;
    int trunc = 0;
    CmdSafetyLevel level = CMD_READ;
    while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
        if (word_made(rs, re, 0) == MADE_LIST) level = CMD_SENSITIVE;
        if (w[0] != '-') continue;
        size_t d = 1 + strspn(w + 1, "abCEGhHlMnNOPRtUvVX");     /* "-nPDb": letters without a value */
        if (w[d] != 'D') continue;
        if (!w[++d] && !next_shell_word(&p, end, w + d, sizeof w - d, &trunc, &rs, &re)) return level;
        if (w[d] && strchr("bru", w[d])) return CMD_WRITE;
    }
    return level;
}

/* A dry run of a package manager: "apt-get purge -s nginx" reports what it
 * would do. Only for the subcommands known to honour the flag, and only with
 * options known not to undo it: "-o APT::Get::Simulate=false" does. */
int is_package_dry_run(const char *cmd, size_t cl, const char *p, const char *end)
{
    static const char apt_flags[] = "-s --simulate --dry-run --just-print --no-act --recon";
    static const char apt_also[] =
        "-y --yes --assume-yes -q -qq --quiet -V --verbose-versions -u --show-upgraded -f --fix-broken "
        "-m --fix-missing --purge --autoremove --auto-remove --no-install-recommends --install-recommends "
        "--no-install-suggests --install-suggests --allow-downgrades --allow-remove-essential --reinstall "
        "--only-upgrade --no-upgrade --ignore-hold --with-new-pkgs --no-remove -d --download-only -t= "
        "--target-release= --default-release=";
    static const struct {
        const char *cmd, *subs, *flags, *also;
    } rules[] = {
        { "apt-get", "install reinstall remove purge autoremove autopurge upgrade dist-upgrade build-dep", apt_flags, apt_also },
        { "apt", "install reinstall remove purge autoremove autopurge upgrade full-upgrade dist-upgrade build-dep", apt_flags, apt_also },
        { "aptitude", "install reinstall remove purge upgrade safe-upgrade full-upgrade dist-upgrade", "-s --simulate", apt_also },
        { "zypper", "install in remove rm update up dist-upgrade dup patch", "--dry-run",
          "-y --no-confirm -n --non-interactive -l --auto-agree-with-licenses --details -f --force "
          "-r= --repo= --no-recommends --recommends" },
        { "apk", "add del upgrade fix", "--simulate", "-q --quiet -v --verbose -u --upgrade -l --latest -a --available" },
        { "dpkg", "-i --install -r --remove -P --purge --unpack --configure", "--no-act --dry-run --simulate",
          "-a --pending -R --recursive -E -G -O -B --skip-same-version --refuse-downgrade" },
        { NULL, NULL, NULL, NULL }
    };
    char w[256];
    const char *rs, *re;
    int trunc = 0;
    for (int i = 0; rules[i].cmd; i++) {
        if (!tok_eq(cmd, cl, rules[i].cmd)) continue;
        int sub = 0, dry = 0;
        while (next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re)) {
            size_t n = strlen(w);
            int value = 0;
            if (trunc || tok_has_active_expansion(rs, (size_t)(re - rs))) return 0;
            if (!sub && names_have(rules[i].subs, w, n, 0, NULL)) { sub = 1; continue; }
            if (w[0] != '-') { if (!sub) return 0; continue; }
            if (names_have(rules[i].flags, w, n, 0, NULL)) { dry = 1; continue; }
            if (!names_have(rules[i].also, w, strcspn(w, "="), 0, &value) || (!value && strchr(w, '='))) return 0;
            if (value && !strchr(w, '=')) (void)next_shell_word(&p, end, w, sizeof w, &trunc, &rs, &re);
        }
        return sub && dry;
    }
    return 0;
}

/* What the arguments of a command that would rate Read make of it. */
CmdSafetyLevel read_form_level(const char *cmd, size_t cl, const char *p, const char *end,
                               char *why, size_t cap)
{
    CmdSafetyLevel level = CMD_READ;
    if (is_package_dry_run(cmd, cl, p, end)) return level;
    if (tok_eq(cmd, cl, "ifconfig")) {
        level = ifconfig_level(p, end);
        return form_says(level, level == CMD_CRITICAL ? "ifconfig down: drops the interface"
                              : level == CMD_SENSITIVE ? "ifconfig: the shell makes its arguments"
                                                      : "ifconfig: sets something on the interface", why, cap);
    }
    if (tok_eq(cmd, cl, "timedatectl")) {
        level = timedatectl_level(p, end);
        return form_says(level, level == CMD_WRITE ? "timedatectl: changes system clock config"
                                                   : "timedatectl: option outside the known-safe set", why, cap);
    }
    if (tok_eq(cmd, cl, "curl")) {
        level = curl_scheme_level(p, end);
        return form_says(level, level == CMD_WRITE ? "curl: a URL scheme that sends to any service"
                                                   : "curl: a URL scheme outside the known-safe set", why, cap);
    }
    if (tok_eq(cmd, cl, "iptables")) {
        level = iptables_level(p, end);
        return form_says(level, level == CMD_WRITE ? "iptables: changes counters or rules"
                                                   : "iptables: the shell makes its arguments", why, cap);
    }
    if (tok_eq(cmd, cl, "lsof")) {
        level = lsof_level(p, end);
        return form_says(level, level == CMD_WRITE ? "lsof -D: writes its cache file"
                                                   : "lsof: the shell makes its options", why, cap);
    }
    if (tok_eq(cmd, cl, "terraform")) level = terraform_level(p, end);
    if (tok_eq(cmd, cl, "nft") && nft_goes_on(p, end))
        return form_says(CMD_WRITE, "nft: more than one command", why, cap);
    /* the subcommand comes first: a row of the tables has been matched */
    const char *q = p, *ts;
    size_t tl;
    int first = next_token_to(&q, end, &ts, &tl);
    for (const OptionRule *r = option_rules; first && r->cmd; r++) {
        if (!tok_eq(cmd, cl, r->cmd) || (r->subs && !names_have(r->subs, ts, tl, 0, NULL))) continue;
        if (tok_eq(cmd, cl, "docker") && tok_eq(ts, tl, "top")) break;     /* ps's options */
        if (tok_eq(cmd, cl, "nft") || ts[0] != '-') p = q;
        level = options_level(r, p, end);
        break;
    }
    if (level > CMD_READ && why && cap > 0)
        snprintf(why, cap, level >= CMD_WRITE ? "%.*s: an option that writes or runs something"
                                              : "%.*s: option outside the known-safe set", (int)cl, cmd);
    return level;
}

/* The least that the segment rates for what its arguments say; `rated` is
 * what its command and subcommand say. */
CmdSafetyLevel classify_forms(const char *seg, size_t seg_len, CmdSafetyLevel rated,
                              char *why, size_t cap)
{
    /* names PowerShell has for commands of its own */
    static const char *const cmdlets[] = {
        "cat", "compare", "curl", "diff", "dir", "echo", "h", "history", "kill", "ls", "man", "more",
        "mount", "ps", "pwd", "sleep", "sort", "tee", "type", "wget", "write", NULL
    };
    static const char *const sort[] = { "sort", NULL };
    static const char *const rpms[] = { "rpm", "rpmbuild", "rpmspec", NULL };
    const char *p = seg, *end = seg + seg_len;
    const char *ts;
    size_t tl;
    char name[COMMAND_NAME];
    if (!next_token_to(&p, end, &ts, &tl)) return CMD_READ;
    size_t n = command_word_name(ts, tl, tok_mode == QMODE_POSIX, name);
    if (!n) return CMD_READ;

    if (sens_caret_ruleset) {                      /* the host may run PowerShell or cmd */
        if (form_is(name, n, sort) && sort_writes(p, end))
            return form_says(CMD_WRITE, "sort /o: writes to a file", why, cap);
        if (has_script_block(p, end, form_is(name, n, cmdlets)))
            return form_says(CMD_SENSITIVE, "script block: runs a command the rules cannot see", why, cap);
    }
    if (form_is(name, n, rpms)) {
        CmdSafetyLevel macro = rpm_macro_level(p, end);
        if (macro > rated) return form_says(macro, "rpm: a macro runs a command", why, cap);
    }
    return rated > CMD_SENSITIVE ? CMD_READ : read_form_level(name, n, p, end, why, cap);
}
