/* src/core/cmd_secret_rules.c -- commands that print secrets, as word
 * patterns. See the header, and cmd_netrules.h for the pattern language. */
#include "cmd_secret_rules.h"
#include <ctype.h>
#include <string.h>

/* ----- Displays of a device's configuration ----- */

static const char *const comware_reads[] = {
    "DISplay {CUrrent-configuration|SAved-configuration|this|DIAgnostic-information} ...",
    "more ... @cfg ...",
    NULL
};

/* A bare "show" prints the candidate configuration in configuration mode. */
static const char *const junos_reads[] = {
    "SHow",
    "SHow CONFiguration ...",
    "run SHow CONFiguration ...",
    NULL
};

static const char *const vyos_reads[] = {
    "SHow",
    "SHow CONFiguration ...",
    "run SHow CONFiguration ...",
    NULL
};

static const char *const mikrotik_reads[] = {
    "... export ...",
    "... secret ... {print|get} ...",      /* /ppp secret print */
    NULL
};

/* Before the platform is known the first commands to a device are judged as
 * Linux: the display commands no Linux system has. */
static const char *const unknown_reads[] = {
    "SHow {RUnning-config|STARtup-config|CONFiguration|TECh-support|full-configuration} ...",
    "do SHow {RUnning-config|STARtup-config|TECh-support} ...",
    "run SHow CONFiguration ...",
    "more {system:RUnning-config|nvram:STARtup-config|flash:config.text} ...",
    "write terminal ...",
    "DISplay {CUrrent-configuration|SAved-configuration} ...",
    "/export ...",
    NULL
};

/* RouterOS 7 writes a path as one word: "/ip/ipsec/export". */
static size_t routeros_leaf(const NetWord *in, size_t n, NetWord *out, size_t cap)
{
    if (n > cap) n = cap;
    for (size_t i = 0; i < n; i++) {
        size_t at = 0;
        for (size_t k = 0; in[i].len > 0 && in[i].s[0] == '/' && k < in[i].len; k++)
            if (in[i].s[k] == '/') at = k + 1;
        out[i].s = in[i].s + at;
        out[i].len = in[i].len - at;
    }
    return n;
}

int cmd_secret_config_display(CmdPlatform platform, const NetWord *words, size_t n)
{
    const char *const *rules;
    NetWord leaf[32];
    switch (platform) {
    case CMD_PLATFORM_HP_COMWARE: rules = comware_reads; break;
    case CMD_PLATFORM_JUNOS:      rules = junos_reads; break;
    case CMD_PLATFORM_VYOS:       rules = vyos_reads; break;
    case CMD_PLATFORM_UNKNOWN:    rules = unknown_reads; break;
    case CMD_PLATFORM_MIKROTIK:
        rules = mikrotik_reads;
        n = routeros_leaf(words, n, leaf, sizeof leaf / sizeof leaf[0]);
        words = leaf;
        break;
    default: return 0;
    }
    for (int i = 0; rules[i]; i++)
        if (netrules_match(rules[i], words, n)) return 1;
    return 0;
}

/* ----- Linux, PowerShell and cmd ----- */

#define STORE "reads stored secrets"
#define TOKEN "prints an access token"
#define ENVIR "reads the environment"
#define HIST  "reads shell history"
#define CREDS "reads credentials"

/* The first row that matches decides; a NULL phrase says "not a secret". A
 * pattern starts with the command's own word. Backslashes are off by the time
 * a word gets here, so HKLM\SAM is "hklmsam". */
static const struct { const char *pattern; const char *phrase; } command_rules[] = {
    /* secret managers */
    { "aws ... secretsmanager ... {get-secret-value|batch-get-secret-value} ...", STORE },
    { "aws ... ssm ... get-parameter* ... --with-decryption ...", STORE },
    { "aws ... configure ... export-credentials ...", CREDS },
    { "aws ... configure ... get ... {aws_secret*|aws_session*} ...", CREDS },
    { "aws ... sts ... {assume-role*|get-federation-token} ...", TOKEN },
    { "aws ... ecr ... get-login-password ...", TOKEN },
    { "aws ... eks ... get-token ...", TOKEN },
    { "aws ... iam ... create-access-key ...", CREDS },
    { "gcloud ... secrets versions access ...", STORE },
    { "gcloud ... auth ... {print-access-token|print-identity-token} ...", TOKEN },
    { "az ... keyvault secret {show|download} ...", STORE },
    { "az ... account get-access-token ...", TOKEN },
    { "az ... storage account keys list ...", STORE },
    { "az ... acr credential show ...", STORE },
    { "vault ... print token ...", TOKEN },
    { "pass {ls|list|find|search|insert|add|edit|generate|rm|remove|delete|mv|rename|cp|copy"
      "|git|init|help|version|--help|--version|-h} ...", NULL },
    { "pass show", NULL },
    { "pass * ...", STORE },
    { "op ... read ...", STORE },
    { "op ... inject ...", STORE },
    { "op ... {item|document} get ...", STORE },
    { "bw ... get {password|item|totp|notes} ...", STORE },
    { "bw ... list items ...", STORE },
    { "bw ... export ...", STORE },
    { "secret-tool {lookup|search} ...", STORE },
    { "security dump-keychain ...", STORE },
    { "security {find-generic-password|find-internet-password} ... {-w|-g} ...", STORE },
    { "sops ... {-d|--decrypt|decrypt} ...", STORE },
    { "ansible-vault {view|decrypt} ...", STORE },

    /* tokens, keys and password databases */
    { "gh auth token ...", TOKEN },
    { "{gh|glab} auth status ... {-t|--show-token*} ...", TOKEN },
    { "wg showconf ...", CREDS },
    { "wg show * {private-key|preshared-keys|dump} ...", CREDS },
    { "nmcli ... {-s|--show-secrets} ...", STORE },
    { "nmcli ... show-password ...", STORE },
    { "getent ... {shadow|gshadow} ...", CREDS },

    /* clusters, containers and services */
    { "{kubectl|oc} ... config ... view ... --raw* ...", CREDS },
    { "{kubectl|oc} ... create token ...", TOKEN },
    { "{kubectl|oc|docker|podman} ... exec ... printenv ...", ENVIR },
    { "{kubectl|oc|docker|podman} ... exec ... env", ENVIR },
    { "{docker|podman} compose ... config ... {--services|--images|--volumes|--networks"
      "|--profiles|--hash*|-q|--quiet} ...", NULL },
    { "docker-compose ... config ... {--services|--images|--volumes|--networks"
      "|--profiles|--hash*|-q|--quiet} ...", NULL },
    { "{docker|podman} compose config ...", ENVIR },
    { "{docker|podman} compose {-f|--file|-p|--project-name|--env-file|--profile} * config ...",
      ENVIR },
    { "docker-compose config ...", ENVIR },
    { "docker-compose {-f|--file|-p|--project-name|--env-file|--profile} * config ...", ENVIR },
    { "helm ... get {values|all} ...", STORE },
    { "systemctl ... show-environment ...", ENVIR },
    { "systemctl ... show ... {-p|--property} environment* ...", ENVIR },
    { "systemctl ... show ... {-penvironment*|--property=environment*} ...", ENVIR },
    { "{terraform|tofu} ... output ... {-json|-raw} ...", STORE },
    { "{terraform|tofu} ... state pull ...", STORE },
    { "{terraform|tofu} ... show ... {-json|--json} ...", STORE },    /* it does not mask them */

    { "fc ... -l* ...", HIST },
    { "doskey ... /history ...", HIST },
    { "{h|ghy}", HIST },

    /* Windows */
    { "cmdkey {/l*|-l*} ...", "lists stored credentials" },
    { "vaultcmd {/listcreds*|-listcreds*} ...", "lists stored credentials" },
    { "netsh wlan ... key=clear ...", "reads Wi-Fi passwords" },
    { "manage-bde ... -protectors ... -get ...", "reads a disk recovery key" },
    { "reg {query|save|export|copy} {hklmsam*|hklmsecurity*|hkey_local_machinesam*"
      "|hkey_local_machinesecurity*} ...", CREDS },
    { "reg query ... {/v|/f} {defaultpassword|pass*|secret*|cred*} ...", CREDS },
    { "{get-itemproperty|gp|get-itempropertyvalue|gpv|get-childitem|gci|get-item|gi|ls|dir} ..."
      " {hklm:sam*|hklm:security*|registry::hkey_local_machinesam*"
      "|registry::hkey_local_machinesecurity*} ...", CREDS },
    { "convertfrom-securestring ...", STORE },
    { "{get-secret|get-azkeyvaultsecret} ... -asplaintext ...", STORE },
    { "get-storedcredential ...", STORE },
    { "get-lapsadpassword ...", STORE },
    { "get-credential ...", "asks you for a password" },
    { "{[environment]::getenvironmentvariables*|[system.environment]::getenvironmentvariables*}"
      " ...", ENVIR },

    { NULL, NULL }
};

/* ----- Commands that print one token or one password ----- */

static const char *const one_token[] = {
    "gh auth token ...",
    "gcloud auth {print-access-token|print-identity-token} ...",
    "gcloud auth application-default print-access-token ...",
    "az account get-access-token ...",
    "aws ecr get-login-password ...",
    "vault print token",
    "vault read -field=* *",
    "vault kv get -field=* *",
    "vault kv get {-mount=*|-field=*} {-mount=*|-field=*} *",
    "pass *",
    "pass show *",
    "op read *",
    "op read {-n|--no-newline} *",
    "op read * {-n|--no-newline}",
    "op item get * --fields *",
    "op item get * --fields * --reveal",
    "op item get * --fields=*",
    "op item get * --fields=* --reveal",
    "bw get {password|totp} *",
    "secret-tool lookup * *",
    "secret-tool lookup * * * *",
    "security {find-generic-password|find-internet-password} ... -w",
    NULL
};

/* Parts of a name that say "a key or a store", wherever they stand: "pass show
 * ssh/id_rsa" prints one item, which is not a token. */
static const char *const not_a_token[] = {
    "private", "ssh", "id_rsa", "id_dsa", "id_ecdsa", "id_ed25519", ".pem", ".key", ".p12",
    ".pfx", ".env", "shadow", "passwd", "history", "kubeconfig", "credentials", NULL
};

static int same_ci(const char *a, const char *lower, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if ((a[i] >= 'A' && a[i] <= 'Z' ? a[i] + 32 : a[i]) != lower[i]) return 0;
    return 1;
}

static int word_has(const NetWord *w, const char *lower)
{
    size_t n = strlen(lower);
    for (size_t i = 0; i + n <= w->len; i++)
        if (same_ci(w->s + i, lower, n)) return 1;
    return 0;
}

/* 1 when the last part of the path is called a token, in the singular:
 * ".vault-token", "github_token.txt", not "tokens.json" or "token.pem". */
static int token_file(const NetWord *w)
{
    size_t from = 0, len = w->len;
    for (size_t i = 0; i < w->len; i++)
        if (w->s[i] == '/') from = i + 1;
    if (len - from > 4 && same_ci(w->s + len - 4, ".txt", 4)) len -= 4;
    return len - from >= 5 && same_ci(w->s + len - 5, "token", 5);
}

int cmd_secret_prints_one_token(const NetWord *words, size_t n)
{
    for (size_t i = 0; i < n; i++)
        for (int k = 0; not_a_token[k]; k++)
            if (word_has(&words[i], not_a_token[k])) return 0;
    if (netrules_match("{cat|gc|get-content|type|<} *", words, n)) return token_file(&words[1]);
    if (netrules_match("printenv *", words, n)) return words[1].len > 0 && words[1].s[0] != '-';
    for (int i = 0; one_token[i]; i++)
        if (netrules_match(one_token[i], words, n)) return 1;
    return 0;
}

/* ----- Commands that send what they are given to another host ----- */

static const char *const senders[] = {
    "{curl|wget|wget2|http|https|xh|xhs|curlie|aria2c|axel|lynx|links|elinks|w3m|grpcurl} ...",
    "{nc|ncat|netcat|nc.openbsd|nc.traditional|socat|telnet|ftp|tftp|lftp|ncftpput|curlftpfs} ...",
    "{websocat|wscat|mosquitto_pub|mqtt|nats|kcat|kafkacat|amqp-publish|snmptrap} ...",
    "{mail|mailx|sendmail|mutt|neomutt|msmtp|swaks|sendemail} ...",
    "{dig|host|nslookup|drill|kdig|delv|dog|doggo|resolvectl|ping|ping6|fping|hping3|nping} ...",
    "{traceroute|traceroute6|tracepath|tracepath6|mtr|tracert|pathping|whois|nmap} ...",
    "{ntfy|pastebinit|croc|wormhole|smbclient|rsync|pscp} ...",
    "getent ... {hosts|ahosts|ahostsv4|ahostsv6} ...",
    "logger ... {-n|--server|-n*|--server=*} ...",
    "openssl ... s_client ...",
    "{iwr|irm|invoke-webrequest|invoke-restmethod|send-mailmessage|start-bitstransfer} ...",
    "{resolve-dnsname|test-connection|test-netconnection|bitsadmin} ...",
    "aws ... s3 {cp|mv|sync} ...",
    "aws ... s3api put-object ...",
    "aws ... {sns|sqs|ses|sesv2|lambda|events|logs|kinesis|firehose} ... {publish*|send*|invoke*|put-*} ...",
    "aws ... {dynamodb|ssm|secretsmanager} ... {put-*|send-command|create-secret|update-secret} ...",
    "gsutil ... {cp|mv|rsync} ...",
    "gcloud ... storage {cp|mv|rsync} ...",
    "gcloud ... pubsub topics publish ...",
    "gcloud ... logging write ...",
    "gcloud ... secrets ... {create|add} ...",
    "az ... storage blob upload* ...",
    "az ... keyvault secret set ...",
    "az ... rest ...",
    "rclone ... {copy|copyto|move|moveto|sync|rcat} ...",
    "{gh|glab} api ...",
    "gh gist {create|edit} ...",
    "{gh|glab} {issue|pr|mr|release|snippet} {create|comment|note|edit|review|upload} ...",
    "{gh|glab} {secret|variable} {set|create} ...",
    "gh workflow run ...",
    NULL
};

/* 0 when no spelling of the pattern's first word starts with the letter that w
 * does: the matcher need not look. */
static int may_start(const char *pattern, const NetWord *w)
{
    if (w->len == 0) return 1;
    int c = tolower((unsigned char)w->s[0]);
    if (pattern[0] != '{') return pattern[0] == '*' || tolower((unsigned char)pattern[0]) == c;
    for (const char *a = pattern + 1; *a && *a != ' '; a++) {
        if (*a == '*' || tolower((unsigned char)*a) == c) return 1;
        while (*a && *a != '|' && *a != ' ') a++;
        if (*a != '|') break;
    }
    return 0;
}

/* The addresses of the service where a cloud machine gets its own credentials. */
const char *cmd_secret_metadata_url(const NetWord *w)
{
    static const char *const hosts[] = {
        "169.254.169.254", "169.254.170.2", "169.254.170.23", "100.100.100.200", "fd00:ec2::254",
        "metadata.google.internal", "/computemetadata/", "metadata.azure.internal", NULL
    };
    static const char *const paths[] = {
        "token", "credential", "service-accounts/default/identity", "?recursive=", "&recursive=", NULL
    };
    int host = 0;
    for (int i = 0; hosts[i] && !host; i++) host = word_has(w, hosts[i]);
    for (int i = 0; host && paths[i]; i++)
        if (word_has(w, paths[i])) return i ? CREDS : TOKEN;
    return NULL;
}

int cmd_secret_sender(const NetWord *words, size_t n)
{
    for (int i = 0; n && senders[i]; i++)
        if (may_start(senders[i], words) && netrules_match(senders[i], words, n)) return 1;
    return 0;
}

/* ----- Files ----- */

/* `parent` NULL: in any directory. A name that starts with '*' is an ending. */
static const struct { const char *parent; const char *name; int last_only; } secret_files[] = {
    { NULL, "*.env", 1 },
    { NULL, ".envrc", 1 },
    { NULL, "kubeconfig.yaml", 0 },       /* not "kubeconfig": the variable's name */
    { NULL, "kubeconfig.yml", 0 },
    { NULL, "k3s.yaml", 0 },
    { "kubernetes", "admin.conf", 0 },
    { "kubernetes", "super-admin.conf", 0 },
    { "run", "secrets", 0 },              /* /run/secrets, /var/run/secrets */
    { "git", "credentials", 1 },          /* ~/.config/git/credentials */
    { ".cargo", "credentials", 0 },
    { ".vnc", "passwd", 0 },
    { ".cargo", "credentials.toml", 0 },
    { ".azure", "msal_token_cache.json", 0 },
    { ".azure", "msal_token_cache.bin", 0 },
    { ".azure", "accesstokens.json", 0 },
    { "gcloud", "credentials.db", 0 },
    { "gcloud", "access_tokens.db", 0 },
    { NULL, ".password-store", 0 },
    { NULL, "rclone.conf", 0 },
    { "config", "database.yml", 0 },      /* Rails */
    { "mysql", "debian.cnf", 0 },
    { NULL, "sasl_passwd", 0 },
    { NULL, "ipsec.secrets", 0 },
    { NULL, "chap-secrets", 0 },
    { NULL, "pap-secrets", 0 },
    { NULL, "wpa_supplicant.conf", 0 },
    { NULL, "*.nmconnection", 0 },
    { NULL, "security-credentials", 0 },  /* the cloud metadata service */
    { NULL, "unattend.xml", 0 },
    { NULL, "autounattend.xml", 0 },
    { "config", "sam", 1 },               /* System32\config\SAM */
    { NULL, "ntds.dit", 0 },
    { NULL, "shadow.bak", 0 },
    { NULL, "gshadow.bak", 0 },
    { "etc", "shadow~", 0 },
    { NULL, "opasswd", 0 },               /* /etc/security/opasswd */
    { NULL, "master.passwd", 0 },         /* BSD */
    { NULL, ".vault_pass", 0 },
    { NULL, ".vault_password", 0 },
    { NULL, ".dockercfg", 0 },
    { NULL, ".authinfo", 0 },
    { NULL, ".authinfo.gpg", 0 },
    { NULL, "pgpass.conf", 0 },
    { NULL, "wallet.dat", 0 },
    { NULL, "logins.json", 0 },           /* Firefox */
    { NULL, "key4.db", 0 },
    { NULL, "secring.gpg", 0 },
    { NULL, "service-account.json", 0 },
    { NULL, "service_account.json", 0 },
    { NULL, "*.jks", 1 },
    { NULL, "*.keystore", 1 },
    { NULL, "*.p8", 1 },
    { NULL, "*.kdb", 1 },
    { NULL, "*.psafe3", 1 },
};

static int name_ci(const char *a, size_t n, const char *lit)
{
    NetWord w = { a, n };
    return strlen(lit) == n && netrules_match(lit, &w, 1);
}

int cmd_secret_file(const char *prev, size_t prev_len, const char *name, size_t len, int last)
{
    for (size_t i = 0; i < sizeof secret_files / sizeof secret_files[0]; i++) {
        const char *want = secret_files[i].name;
        const char *parent = secret_files[i].parent;
        const char *at = name;
        size_t n = len;
        if (secret_files[i].last_only && !last) continue;
        if (want[0] == '*') {
            size_t wl = strlen(++want);
            if (len <= wl) continue;
            at = name + len - wl;
            n = wl;
        }
        if (!name_ci(at, n, want)) continue;
        if (!parent || (prev && name_ci(prev, prev_len, parent))) return 1;
    }
    return 0;
}

static int ends_in(const char *s, size_t n, const char *lower)
{
    size_t l = strlen(lower);
    return n >= l && same_ci(s + n - l, lower, l);
}

/* Takes an ending of the list off name[0..n), the longest first when the list
 * has it first. */
static size_t without_ending(const char *name, size_t n, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (n > strlen(list[i]) && ends_in(name, n, list[i])) return n - strlen(list[i]);
    return n;
}

int cmd_secret_named(const char *name, size_t len, int shown)
{
    static const char *const copies[] = { ".bak", ".old", ".orig", ".save", ".backup", ".swp", "~", NULL };
    static const char *const texts[] = {
        ".txt", ".csv", ".tsv", ".json", ".yaml", ".yml", ".toml", ".ini", ".conf", ".cfg", ".cnf",
        ".config", ".properties", ".xml", ".xlsx", ".xls", ".ods", ".docx", ".doc", ".odt", ".rtf",
        ".lst", ".list", ".dat", ".db", ".sqlite", ".plist", ".env", NULL
    };
    static const char *const after[] = {
        "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "old", "new", "backup", "bak", "list",
        "copy", "export", "final", "all", "prod", "production", "staging",
        "values", "vars", NULL
    };
    /* the last word of the name, its separators taken out */
    static const char *const words[] = {
        "password", "passwords", "passwd", "passwds", "passphrase", "passphrases", "credential",
        "credentials", "creds", "secret", "secrets", "apikey", "apikeys", "accesskey", "accesskeys",
        "privatekey", "privatekeys", "secretkey", "secretkeys", "sshkey", "sshkeys", "deploykey",
        "deploykeys", "encryptionkey", "rootkey", "masterkey", "recoverycodes", "backupcodes",
        "recoverykey", "recoverykeys", "seedphrase", "mnemonic", "vaultpass", NULL
    };
    static const char *const whole[] = { "pass", "pwds", "logins", "shadow", "gshadow", NULL };
    static const char *const keys[] = {
        "_key", "-key", "_rsa", "-rsa", "_dsa", "-dsa", "_ecdsa", "-ecdsa", "_ed25519", "-ed25519", NULL
    };
    static const char *const no_token[] = { "design", "special", "added", "style", "theme", "color", NULL };
    static const char *const parts[] = { "password", "assword", "credential", "secret", "token", NULL };
    static const char *const starts[] = {
        "pass", "passw", "passwo", "cred", "secr", "secre", "shad", "deploy", NULL
    };
    NetWord w = { name, len };
    size_t globs = 0, n = len;
    for (size_t i = 0; i < len; i++) globs += name[i] == '*' || name[i] == '?' || name[i] == '[';
    n = without_ending(name, n, copies);
    size_t stem = without_ending(name, n, texts);
    int text = stem != n;

    if (globs) {
        size_t dot = n;
        while (dot > 0 && name[dot - 1] != '.') dot--;
        if (!shown) return 0;
        if (!text && dot > 0 && !memchr(name + dot, '*', n - dot) && !memchr(name + dot, '?', n - dot) &&
            !memchr(name + dot, '[', n - dot))
            return 0;
        for (int i = 0; parts[i]; i++)
            if (word_has(&w, parts[i])) return 1;
        for (int i = 0; starts[i]; i++) {
            size_t l = strlen(starts[i]);
            if (len > l && same_ci(name, starts[i], l) && strchr("*?[", name[l])) return 1;
        }
        return 0;
    }
    if (!text && !shown) return 0;
    if (!text && memchr(name, '.', n) != NULL) return 0;

    char flat[64] = "";
    size_t f = 0;
    if (stem > 256) return 0;                      /* no file name is longer */
    for (size_t i = stem > 63 ? stem - 63 : 0; i < stem; i++)
        if (!strchr("-_. ()", name[i])) flat[f++] = name[i];
    int bare = !text && f == stem;                 /* one word, no separator */
    for (size_t cut = without_ending(flat, f, after); cut != f; cut = without_ending(flat, f, after))
        f = cut;
    if (!text && f == 6 && same_ci(flat, "passwd", 6)) return 0;    /* /etc/passwd */
    for (int i = 0; whole[i]; i++)
        if (f == strlen(whole[i]) && same_ci(flat, whole[i], f)) return i > 0 || text;
    for (int i = 0; words[i]; i++)
        if (ends_in(flat, f, words[i])) return text || !bare || strlen(words[i]) == f;
    if (ends_in(flat, f, "token") || ends_in(flat, f, "tokens")) {
        for (int i = 0; no_token[i]; i++)
            if (word_has(&w, no_token[i])) return 0;
        return 1;
    }
    return !text && without_ending(name, stem, keys) != stem;
}

static int first_word_is(const char *pattern, const NetWord *w)
{
    if (!may_start(pattern, w)) return 0;
    char first[160];
    size_t n = strcspn(pattern, " ");
    if (n >= sizeof first) return 1;
    memcpy(first, pattern, n);
    first[n] = '\0';
    return netrules_match(first, w, 1);
}

int cmd_secret_command_known(const char *word, size_t len)
{
    NetWord w = { word, len };
    if (len == 0) return 0;
    for (int i = 0; command_rules[i].pattern; i++)
        if (first_word_is(command_rules[i].pattern, &w)) return 1;
    return 0;
}

int cmd_secret_sender_known(const char *word, size_t len)
{
    NetWord w = { word, len };
    if (len == 0) return 0;
    for (int i = 0; senders[i]; i++)
        if (first_word_is(senders[i], &w)) return 1;
    return 0;
}

const char *cmd_secret_command_phrase(const NetWord *words, size_t n)
{
    for (int i = 0; n && command_rules[i].pattern; i++)
        if (may_start(command_rules[i].pattern, words) && netrules_match(command_rules[i].pattern, words, n)) return command_rules[i].phrase;
    return NULL;
}
