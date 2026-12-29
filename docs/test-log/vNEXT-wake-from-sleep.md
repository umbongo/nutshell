# vNEXT: SSH tabs after the PC slept (PR not opened yet)

**Status**: NOT RUN
**Needs**: a build with the change, a PC that can sleep, an SSH host
**Time**: 10 minutes, most of it waiting

Rename this file to the version that carries the change. The rule (90 seconds
without a byte, a fresh 30 seconds after a sleep) is proven in `make test` on a
fake clock (`tests/test_link_watch.c`). No automated test can put a PC to sleep:
whether the network adapter and the server keep the connection is what these
checks show. In the debug log a wake reads `ssh.link.wake`.

1. **A healthy session survives a sleep**
   Do: Open two SSH tabs and leave both at the prompt. Put the PC to sleep for 3 minutes, then wake it and touch nothing for a minute. Then press Enter in each tab.
   Expect: Both tabs stay green, with no `[Connection timed out]`, and answer.
   If it fails: Note which line each tab shows and how long after the wake. `[Connection lost]` means that Windows or the server really closed the connection, which is not this fault.
   Result:

2. **A session that died in the sleep is reported**
   Do: With an SSH tab open, put the PC to sleep for 3 minutes. Before waking it, cut its network (pull the cable, or turn the Wi-Fi access point off). Wake it and wait without typing.
   Expect: About 30 seconds after the wake the tab turns red and shows `[Connection timed out]`, or sooner `[Connection lost]`.
   If it fails: Note how long it stayed green.
   Result:
