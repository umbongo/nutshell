# Security policy

## Supported versions

Only the latest release of Nutshell gets security fixes. Please check that the
problem is still there in that release before you report it.

## Reporting a vulnerability

Do not put the details of a vulnerability in a public issue, pull request or
discussion.

1. On this repository's page on GitHub, open the **Security** tab and choose
   **Report a vulnerability**. The report is visible only to you and the
   maintainers.
2. If that button is not there, open an issue that asks for a private way to
   get in touch. Say only that you have a security report, and give no details.

## What to include

- The version and library versions, as printed by `nutshell.exe -v`
- Your Windows version
- The kind of session (SSH, telnet or local shell) and, where it matters, what
  is at the other end
- The steps that reproduce the problem, what happens and what you expected
- What an attacker needs, and what they gain

Remove passwords, keys, API keys, host names and anything else that is private
from logs, screenshots and configuration files before you attach them.

## Scope

The [threat model in the README](README.md#security) says what Nutshell assumes
and what it does not protect against.

In scope, for example:

- A remote host, a terminal stream or an AI reply that makes Nutshell run code,
  run a command without the approval your settings require, or crash in a way
  that could be exploited
- A command that is classified as less dangerous than it is
- A stored password or API key that can be read without the Windows account
  that saved it, or a password, passphrase or key that ends up in a log
- A host key check that can be bypassed
- A flaw in libssh2, OpenSSL or zlib, which are built into the exe, that
  affects Nutshell

Out of scope:

- What the threat model lists as not protected against, such as another program
  running under your own Windows account
- Telnet traffic being readable on the network: the protocol is not encrypted
- Commands run within the level you chose for **Auto-approve**, when they are
  classified correctly
