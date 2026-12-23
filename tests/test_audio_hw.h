/* What this machine's audio hardware allows the wintest to do. A test run must
 * never record from a real microphone or be heard: each test that would open a
 * device asks first and skips. Counting devices opens none. */
#ifndef NUTSHELL_TEST_AUDIO_HW_H
#define NUTSHELL_TEST_AUDIO_HW_H

#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>

static inline int test_has_mic(void)
{
    return waveInGetNumDevs() > 0;
}

/* A speaker on real Windows. Wine on a build host is left to play: its output
 * goes to a null driver or nowhere. */
static inline int test_has_speaker(void)
{
    return waveOutGetNumDevs() > 0 &&
           !GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version");
}

/* First thing in a test that opens the capture device. */
#define SKIP_IF_MIC() do { \
    if (test_has_mic()) { \
        printf("    SKIP: a capture device is present; this test would record from it\n"); \
        TEST_END(); \
    } } while (0)

#endif
