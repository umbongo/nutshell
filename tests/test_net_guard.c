#include "test_framework.h"
#include "net_guard.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

int test_net_url_parse_basic(void)
{
    TEST_BEGIN();
    NetUrlParts p;
    ASSERT_EQ(net_url_parse("http://example.com", &p), 0);
    ASSERT_EQ(p.https, 0);
    ASSERT_STR_EQ(p.host, "example.com");
    ASSERT_EQ(p.port, 80);
    ASSERT_STR_EQ(p.path, "/");

    ASSERT_EQ(net_url_parse("https://example.com:8443/a?b#c", &p), 0);
    ASSERT_EQ(p.https, 1);
    ASSERT_STR_EQ(p.host, "example.com");
    ASSERT_EQ(p.port, 8443);
    ASSERT_STR_EQ(p.path, "/a?b");

    ASSERT_EQ(net_url_parse("https://example.com", &p), 0);
    ASSERT_EQ(p.port, 443);

    ASSERT_EQ(net_url_parse("HTTP://Example.com/x", &p), 0);
    ASSERT_EQ(p.https, 0);
    ASSERT_EQ(p.port, 80);
    ASSERT_STR_EQ(p.path, "/x");

    ASSERT_EQ(net_url_parse("HtTpS://Example.com/x", &p), 0);
    ASSERT_EQ(p.https, 1);

    ASSERT_EQ(net_url_parse("http://example.com?q=1", &p), 0);
    ASSERT_STR_EQ(p.host, "example.com");
    ASSERT_STR_EQ(p.path, "/?q=1");

    ASSERT_EQ(net_url_parse("http://example.com:/x", &p), 0);
    ASSERT_EQ(p.port, 80);
    ASSERT_STR_EQ(p.path, "/x");

    ASSERT_EQ(net_url_parse("http://example.com#frag", &p), 0);
    ASSERT_STR_EQ(p.path, "/");
    TEST_END();
}

int test_net_url_parse_userinfo_and_delims(void)
{
    TEST_BEGIN();
    NetUrlParts p;
    ASSERT_EQ(net_url_parse("http://user:pw@10.0.0.1/", &p), 0);
    ASSERT_STR_EQ(p.host, "10.0.0.1");
    ASSERT_EQ(net_url_parse("http://evil.test@127.0.0.1/", &p), 0);
    ASSERT_STR_EQ(p.host, "127.0.0.1");
    ASSERT_EQ(net_url_parse("http://127.0.0.1#@evil.test/", &p), 0);
    ASSERT_STR_EQ(p.host, "127.0.0.1");
    ASSERT_STR_EQ(p.path, "/");
    ASSERT_EQ(net_url_parse("http://127.0.0.1?@evil.test/", &p), 0);
    ASSERT_STR_EQ(p.host, "127.0.0.1");
    ASSERT_STR_EQ(p.path, "/?@evil.test/");
    /* the last @ in the authority wins */
    ASSERT_EQ(net_url_parse("http://a@b@10.0.0.2:81/p", &p), 0);
    ASSERT_STR_EQ(p.host, "10.0.0.2");
    ASSERT_EQ(p.port, 81);
    TEST_END();
}

int test_net_url_parse_ipv6_literal(void)
{
    TEST_BEGIN();
    NetUrlParts p;
    ASSERT_EQ(net_url_parse("http://[::1]:8080/x", &p), 0);
    ASSERT_STR_EQ(p.host, "::1");
    ASSERT_EQ(p.port, 8080);
    ASSERT_STR_EQ(p.path, "/x");
    ASSERT_EQ(net_url_parse("https://[fe80::1]/", &p), 0);
    ASSERT_STR_EQ(p.host, "fe80::1");
    ASSERT_EQ(p.port, 443);
    TEST_END();
}

int test_net_url_parse_refuses(void)
{
    TEST_BEGIN();
    NetUrlParts p;
    char longurl[NET_URL_MAX + 8];
    char longhost[NET_HOST_MAX + 32];
    ASSERT_EQ(net_url_parse(NULL, &p), -1);
    ASSERT_EQ(net_url_parse("", &p), -1);
    ASSERT_EQ(net_url_parse("ftp://x/", &p), -1);
    ASSERT_EQ(net_url_parse("file:///etc/passwd", &p), -1);
    ASSERT_EQ(net_url_parse("http://", &p), -1);
    ASSERT_EQ(net_url_parse("http:///x", &p), -1);
    ASSERT_EQ(net_url_parse("http://:80/", &p), -1);
    ASSERT_EQ(net_url_parse("http://host:0/", &p), -1);
    ASSERT_EQ(net_url_parse("http://host:65536/", &p), -1);
    ASSERT_EQ(net_url_parse("http://host:8a/", &p), -1);
    ASSERT_EQ(net_url_parse("http://[::1/", &p), -1);
    ASSERT_EQ(net_url_parse("http://a\\@b/", &p), -1);
    ASSERT_EQ(net_url_parse("http://a b/", &p), -1);
    ASSERT_EQ(net_url_parse("http://a\tb/", &p), -1);
    ASSERT_EQ(net_url_parse("http://a/\x7f", &p), -1);
    ASSERT_EQ(net_url_parse("http://a/\x01", &p), -1);
    ASSERT_EQ(net_url_parse("http://a/\n", &p), -1);
    ASSERT_EQ(net_url_parse("http://example.com", NULL), -1);
    /* brackets hold an IPv6 literal only: hex digits, ':' and '.', with a ':' */
    ASSERT_EQ(net_url_parse("http://[localhost]/", &p), -1);
    ASSERT_EQ(net_url_parse("http://[127.0.0.1]/", &p), -1);
    ASSERT_EQ(net_url_parse("http://[fe80::1%25eth0]/", &p), -1);
    ASSERT_EQ(net_url_parse("http://[]/", &p), -1);
    ASSERT_EQ(net_url_parse("http://[::1]x/", &p), -1);
    /* regression pins */
    ASSERT_EQ(net_url_parse("http://127.0.0.1\\@evil.test/", &p), -1);
    ASSERT_EQ(net_url_parse("http://host:00/", &p), -1);
    ASSERT_EQ(net_url_parse("http://a@/", &p), -1);
    ASSERT_EQ(net_url_parse("http://host:65535/", &p), 0);
    ASSERT_EQ(p.port, 65535);

    /* exactly NET_URL_MAX bytes is refused, one fewer is fine */
    memset(longurl, 'a', sizeof longurl);
    memcpy(longurl, "http://h/", 9);
    longurl[NET_URL_MAX] = '\0';
    ASSERT_EQ(net_url_parse(longurl, &p), -1);
    longurl[NET_URL_MAX - 1] = '\0';
    ASSERT_EQ(net_url_parse(longurl, &p), 0);

    /* a host of NET_HOST_MAX bytes is refused, one shorter is accepted */
    memset(longhost, 'h', sizeof longhost);
    memcpy(longhost, "http://", 7);
    memcpy(longhost + 7 + NET_HOST_MAX, "/x", 3);
    ASSERT_EQ(net_url_parse(longhost, &p), -1);
    memcpy(longhost + 7 + NET_HOST_MAX - 1, "/x", 3);
    ASSERT_EQ(net_url_parse(longhost, &p), 0);
    ASSERT_EQ(strlen(p.host), (size_t)(NET_HOST_MAX - 1));
    TEST_END();
}

int test_net_url_parse_refuses_non_ascii_hosts(void)
{
    TEST_BEGIN();
    NetUrlParts p;
    /* full-width digits: U+FF11 U+FF12 U+FF17 then ".0.0.1" -- IDN mapping
     * would turn it into 127.0.0.1 behind the guard's back */
    ASSERT_EQ(net_url_parse("http://\xef\xbc\x91\xef\xbc\x92\xef\xbc\x97.0.0.1/", &p), -1);
    /* a UTF-8 IDN host: WinHttpConnect needs punycode, so it is refused */
    ASSERT_EQ(net_url_parse("http://caf\xc3\xa9.test/", &p), -1);
    ASSERT_EQ(net_url_parse("https://caf\xc3\xa9.test:8443/x", &p), -1);
    ASSERT_EQ(net_url_parse("https://user@caf\xc3\xa9.test/", &p), -1);
    /* an ASCII host with a non-ASCII path or query still parses */
    ASSERT_EQ(net_url_parse("http://example.com/caf\xc3\xa9?q=\xc3\xa9", &p), 0);
    ASSERT_STR_EQ(p.host, "example.com");
    ASSERT_STR_EQ(p.path, "/caf\xc3\xa9?q=\xc3\xa9");
    /* an unparseable http URL still warns about cleartext */
    ASSERT_EQ(net_url_cleartext_remote("http://caf\xc3\xa9.test/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://\xef\xbc\x91\xef\xbc\x92\xef\xbc\x97.0.0.1/"), 1);
    TEST_END();
}

int test_net_url_cleartext_remote(void)
{
    TEST_BEGIN();
    ASSERT_EQ(net_url_cleartext_remote("http://example.com/v1"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://myhost/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://10.0.0.5/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://127.1/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://256.0.0.1/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://127.0.0.1.evil.test/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://localhost.evil.test/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://localhost@evil.test/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://[localhost]/"), 1);
    ASSERT_EQ(net_url_cleartext_remote("http://[127.0.0.1]/"), 1);

    ASSERT_EQ(net_url_cleartext_remote("http://localhost:11434/v1"), 0);
    ASSERT_EQ(net_url_cleartext_remote("http://LOCALHOST./v1"), 0);
    ASSERT_EQ(net_url_cleartext_remote("http://127.0.0.1:8080"), 0);
    ASSERT_EQ(net_url_cleartext_remote("http://127.5.6.7/"), 0);
    ASSERT_EQ(net_url_cleartext_remote("http://[::1]:8080/"), 0);
    ASSERT_EQ(net_url_cleartext_remote("http://user@localhost/"), 0);
    ASSERT_EQ(net_url_cleartext_remote("https://example.com"), 0);
    ASSERT_EQ(net_url_cleartext_remote(""), 0);
    ASSERT_EQ(net_url_cleartext_remote(NULL), 0);
    ASSERT_EQ(net_url_cleartext_remote("ftp://example.com"), 0);
    TEST_END();
}

int test_net_text_escape(void)
{
    TEST_BEGIN();
    char out[64];
    size_t n;

    n = net_text_escape("{\"a\":\"\x01\"}", 8, out, sizeof out);
    ASSERT_STR_EQ(out, "{\"a\":\"\\x01\"");
    ASSERT_EQ(n, strlen(out));

    /* an embedded NUL is escaped, since the length is explicit */
    n = net_text_escape("a\0b", 3, out, sizeof out);
    ASSERT_STR_EQ(out, "a\\x00b");

    /* a length shorter than the text stops there */
    net_text_escape("abcdef", 3, out, sizeof out);
    ASSERT_STR_EQ(out, "abc");

    net_text_escape("", 0, out, sizeof out);
    ASSERT_STR_EQ(out, "");
    ASSERT_EQ(net_text_escape("x", 1, out, 0), (size_t)0);
    ASSERT_EQ(net_text_escape("x", 1, NULL, 5), (size_t)0);

    /* the cut ends in U+2026 */
    n = net_text_escape("abcdefghij", 10, out, 8);
    ASSERT_STR_EQ(out, "abcd\xE2\x80\xA6");
    ASSERT_EQ(n, (size_t)7);
    TEST_END();
}
