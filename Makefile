# Makefile for Nutshell
#
# Supported build hosts:
#   Linux  — cross-compile with x86_64-w64-mingw32-gcc and vcpkg static libs.
#            Run: make clean && make release
#   Windows (MSYS2 MINGW64) — build natively with pacman-installed libs:
#            pacman -S mingw-w64-x86_64-make mingw-w64-x86_64-libssh2 \
#                      mingw-w64-x86_64-openssl mingw-w64-x86_64-zlib mingw-w64-x86_64-upx
#            Run: mingw32-make clean && mingw32-make release
#            (use mingw32-make, not the MSYS `make`, which mangles gcc's temp path)
#
# The `test` target builds and runs the native unit tests on either host.

ifeq ($(OS),Windows_NT)
HOST_WINDOWS = yes
endif

CC = x86_64-w64-mingw32-gcc

ifeq ($(HOST_WINDOWS),yes)
WINDRES = windres
DLLTOOL = dlltool
else
WINDRES = x86_64-w64-mingw32-windres
DLLTOOL = x86_64-w64-mingw32-dlltool
endif

ifeq ($(HOST_WINDOWS),yes)
# MSYS2 host: gcc's default search paths already cover the pacman-installed
# libssh2 / OpenSSL / zlib, so no extra -I/-L is needed. Link statically so the
# resulting exe does not depend on the MSYS2 DLLs.
DEP_INC   =
DEP_LIB   =
ZLIB      = -lz
LINK_MODE = -static
FMT_FIX   =
EXE       = .exe
else
VCPKG_LIB = $(HOME)/vcpkg/installed/x64-mingw-gcc-static/lib
VCPKG_INC = $(HOME)/vcpkg/installed/x64-mingw-gcc-static/include
DEP_INC   = -I$(VCPKG_INC)
DEP_LIB   = -L$(VCPKG_LIB)
ZLIB      = -lzlib
LINK_MODE =
# mingw-w64 13 headers (Ubuntu 26.04 cross-compiler) declare the printf/scanf family
# with an asm label to __mingw_* (gnu_printf checking) instead of defining them inline,
# so GCC's builtin for each name now checks the same call a second time with its
# ms_printf/ms_scanf format, which rejects %z and %hh (-Werror then fails the build).
# Dropping the builtin leaves only the header's gnu_printf check. Runtime is unchanged:
# same CRT (msvcrt.dll), same __mingw_* callees. vsnprintf/vsprintf are inline in the
# header and unaffected. Not set for the MSYS2 toolchain (unproven there).
FMT_FIX   = -fno-builtin-printf -fno-builtin-fprintf -fno-builtin-sprintf -fno-builtin-snprintf \
            -fno-builtin-vprintf -fno-builtin-vfprintf -fno-builtin-scanf -fno-builtin-fscanf -fno-builtin-sscanf
EXE       =
endif

# Stack protection (2026-12-29): a canary in every function that holds a buffer or
# takes the address of a local, checked before it returns, so an overrun aborts the
# process instead of running on. Passed when compiling and again when linking,
# because with -flto the code is generated at link time. __stack_chk_fail comes from
# libmingwex.a on the MSYS2 toolchain, so no DLL is added. SSP_LINK is for the Linux
# cross toolchain, which may add -lssp itself: -static makes ld take libssp.a, never
# libssp.dll.a (nutshell.exe must stay a single file; MSYS2 already links -static).
SSP = -fstack-protector-strong
ifeq ($(HOST_WINDOWS),yes)
SSP_LINK =
else
SSP_LINK = -static
endif

CFLAGS = -std=c11 -Wall -Wextra -Werror -Wpedantic -Wshadow -Wformat=2 -Wconversion $(FMT_FIX) \
         -Os -ffunction-sections -fdata-sections -flto $(SSP) \
         -Isrc -Isrc/core -Isrc/config -Isrc/crypto $(DEP_INC) -Isrc/term -Isrc/ssh -Isrc/ui
LDFLAGS = -mwindows -Os -flto $(SSP) -Wl,--gc-sections -s $(LINK_MODE) $(SSP_LINK) \
          $(DEP_LIB) -lssh2 -lssl -lcrypto $(ZLIB) $(DELAY_LIBS) -ldelayimp -lbcrypt \
          -lgdiplus -lole32 -lshlwapi -lshell32 -lws2_32 -lgdi32 -luser32 -lcomctl32 -lm
# dwmapi.dll is not a KnownDLL, unlike everything else above (DLL
# search-order hardening, 2026-09-24): DwmSetWindowAttribute is resolved at
# runtime instead (src/ui/dwm_util.c), so -ldwmapi is deliberately absent.
# crypt32.dll and winhttp.dll are not KnownDLLs either, but unlike dwmapi
# they are pulled in by statically-linked code this build doesn't own
# (crypt32: OpenSSL's Windows cert-store loader inside libcrypto.a) or that
# calls through many entry points (winhttp: the AI panel's HTTP client) --
# hand-resolving each call site the way dwm_util.c/crypto_dpapi.c do isn't
# practical, so these two are linked as delay-imports instead: dlltool
# builds an import library ($(DELAY_LIBS), below) whose thunks call
# LoadLibrary/GetProcAddress through __delayLoadHelper2 the first time each
# function is actually called, by which point WinMain's
# SetDefaultDllDirectories/SetDllDirectoryW (src/main.c) has already
# restricted the search path. The helper comes from libmingwex.a (delayimp.o):
# this toolchain's libdelayimp.a is an empty archive, so -ldelayimp is a
# harmless leftover. src/ui/dll_hook_win.c defines __pfnDliNotifyHook2 (the
# helper leaves it undefined) to record each delay-loaded DLL's name for
# --self-report.

# See build-support/delayload/*.def for exactly which symbols each of these
# two DLLs needs to export (only what nutshell.exe actually calls -- the
# .def files are hand-written, not gendef'd against the real DLLs' full
# export tables). Built under build/, never committed (*.a is gitignored).
DELAY_DEF_DIR = build-support/delayload
DELAY_LIB_DIR = build/delayload
DELAY_LIBS    = $(DELAY_LIB_DIR)/libcrypt32_delay.a $(DELAY_LIB_DIR)/libwinhttp_delay.a $(DELAY_LIB_DIR)/libwtsapi32_delay.a

$(DELAY_LIB_DIR)/lib%_delay.a: $(DELAY_DEF_DIR)/%.def
	@mkdir -p $(DELAY_LIB_DIR)
	$(DLLTOOL) --input-def $< --dllname $*.dll --output-delaylib $@

# Source directories
SRC_DIRS = src src/core src/config src/crypto src/term src/ssh src/ui

# Find all .c files in source directories
SRCS = $(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.c))

# Resources
RC_SRCS = src/ui/resource.rc src/ui/nutshell.rc

# Object files
OBJS = $(SRCS:.c=.o) $(RC_SRCS:.rc=.o)

# Build directory and target
BUILD_DIR = build/win
TARGET = $(BUILD_DIR)/nutshell.exe

# Test configuration (native gcc on the build host)
TEST_CC = gcc
TEST_CFLAGS = -std=c11 -Wall -Wextra -Werror -g \
              -Isrc -Isrc/core -Isrc/config -Isrc/crypto -Isrc/term -Isrc/ssh -Isrc/ui \
              -D_TEST -Wno-unused-function $(SSP)

# Extra system libs needed on Windows: static OpenSSL/libssh2 deps, plus the
# WinHTTP/GDI calls that src/core makes under #ifdef _WIN32.  The 16 MB stack
# matches Linux (Windows defaults to 1 MB; some tests keep large structs on the stack).
ifeq ($(HOST_WINDOWS),yes)
TEST_SYS_LIBS = $(ZLIB) -lcrypt32 -lbcrypt -lws2_32 -lwinhttp -lgdi32 -luser32 -lshlwapi \
                -Wl,--stack,16777216
else
TEST_SYS_LIBS =
# -std=c11 is strict ISO C, so glibc hides every POSIX declaration behind
# __STRICT_ANSI__ -- including fdopen(), which tests/test_framework.h needs
# to create scratch files with owner-only permissions. Without this the
# call compiles to an implicit int-returning declaration, the FILE* is
# truncated to 32 bits, and the first fputs() segfaults. MinGW declares
# these regardless, so the Windows test build must NOT set this: there it
# would hide the MS-specific declarations instead.
TEST_CFLAGS += -D_POSIX_C_SOURCE=200809L
endif

# The cancel-token race test (tests/test_ai_netcancel.c) uses pthreads off Windows.
ifneq ($(HOST_WINDOWS),yes)
TEST_CFLAGS += -pthread
endif

# Auto-detect libssh2 availability for test linking.
# (Links to a real file rather than /dev/null: MinGW ld cannot write to /dev/null.)
DETECT_OUT = build/.detect$(EXE)
HAS_LIBSSH2 := $(shell mkdir -p build && echo 'int main(){}' | $(TEST_CC) -xc - -lssh2 -lssl -lcrypto -o $(DETECT_OUT) 2>/dev/null && echo yes || echo no)
# Auto-detect OpenSSL availability (may be present even without libssh2)
HAS_OPENSSL := $(shell mkdir -p build && echo 'int main(){}' | $(TEST_CC) -xc - -lssl -lcrypto -o $(DETECT_OUT) 2>/dev/null && echo yes || echo no)

ifeq ($(HAS_LIBSSH2),yes)
TEST_LDFLAGS = $(LINK_MODE) -lssh2 -lssl -lcrypto $(TEST_SYS_LIBS) -lm
else ifeq ($(HAS_OPENSSL),yes)
TEST_CFLAGS += -DNO_SSH_LIBS -Itests/stubs
TEST_LDFLAGS = $(LINK_MODE) -lssl -lcrypto $(TEST_SYS_LIBS) -lm
else
TEST_CFLAGS += -DNO_SSH_LIBS -Itests/stubs
TEST_LDFLAGS = -lm
endif

ifneq ($(HOST_WINDOWS),yes)
TEST_LDFLAGS += -pthread
endif

# Exclude Windows-only UI files and main entry point from test build
NON_TEST_SRCS = src/main.c $(wildcard src/ui/*.c)

# Win32-only tests belong to the `wintest` harness, never to `test`
WIN_ONLY_TESTS = tests/test_admin_pty_win.c tests/test_winhttp_open_win.c tests/test_icons.c tests/test_local_pty.c tests/test_crypto_dpapi_win.c tests/test_renderer_wide_win.c tests/test_origin_margin_win.c tests/win_runner.c tests/test_ns_check_win.c \
                 tests/test_md_render_win.c tests/test_chat_select_win.c tests/test_ai_input_text_win.c \
                 tests/test_pw_reveal_win.c tests/test_telnet_io_win.c \
                 tests/test_ns_tip_win.c tests/test_ns_label_win.c tests/test_clipboard_win.c tests/test_ns_show_win.c tests/test_settings_label_win.c \
                 tests/test_notice_dlg_win.c tests/test_voice_audio_win.c tests/test_voice_render_win.c tests/test_voice_stt_win.c tests/test_voice_net_win.c tests/test_voice_ptt_win.c tests/test_voice_ws_win.c tests/test_voice_live_win.c tests/test_voice_lock_win.c tests/test_voice_tts_win.c tests/test_voice_aispeech_win.c tests/test_voice_conv_win.c tests/test_voice_read_win.c tests/ws_loopback_win.c tests/http_loopback_win.c tests/test_ns_slider_win.c tests/test_ns_draw_level_meter_win.c tests/test_ns_draw_key_win.c tests/test_ai_netcancel_win.c tests/test_ai_approval_menu_win.c tests/test_private_file_win.c tests/test_ai_http_chat_win.c tests/test_ai_panel_win.c

# Exclude SSH/knownhosts networking files when libssh2 is unavailable
# (tests then compile against the stub header in tests/stubs/)
ifeq ($(HAS_LIBSSH2),no)
NON_TEST_SRCS += src/term/ssh_session.c src/term/ssh_channel.c src/term/ssh_pty.c \
                 src/config/ssh_io.c src/term/knownhosts.c
NON_TEST_IMPL = $(WIN_ONLY_TESTS) tests/test_ssh.c tests/session.c tests/test_knownhosts.c tests/test_key_auth.c \
                tests/fake_libssh2.c tests/test_ssh_transport.c tests/test_ssh_signin.c
else
NON_TEST_IMPL = $(WIN_ONLY_TESTS)
# The libssh2 calls of the SSH transport, sent through tests/fake_libssh2.c in the
# native test runner only (never the fuzzers, wintest or the app): a test can put a
# scripted server in their place, and without one they go on to the real libssh2,
# which stays linked. ld ignores a name the libssh2 at hand does not have.
FAKE_SSH_CALLS = libssh2_session_init_ex libssh2_session_free libssh2_session_disconnect_ex \
                 libssh2_session_handshake libssh2_session_abstract \
                 libssh2_session_callback_set libssh2_session_callback_set2 \
                 libssh2_session_set_blocking libssh2_session_set_timeout \
                 libssh2_session_last_errno libssh2_session_banner_get libssh2_keepalive_config \
                 libssh2_keepalive_send \
                 libssh2_userauth_list libssh2_userauth_authenticated \
                 libssh2_userauth_password_ex libssh2_userauth_publickey_fromfile_ex \
                 libssh2_userauth_keyboard_interactive_ex \
                 libssh2_channel_open_ex libssh2_channel_close libssh2_channel_free \
                 libssh2_channel_eof libssh2_channel_read_ex libssh2_channel_write_ex \
                 libssh2_channel_request_pty_ex libssh2_channel_request_pty_size_ex \
                 libssh2_channel_process_startup
endif
# The file calls a failing config save is made of (tests/test_config_save_faults.c):
# passed through unless that test asks for a fault. The __imp_ names are how
# Windows code reaches the ones that live in a DLL.
ifeq ($(HOST_WINDOWS),yes)
FAKE_FILE_CALLS = fflush fclose __imp__fdopen __imp__commit __imp_MoveFileExA
else
FAKE_FILE_CALLS = fflush fclose fdopen fsync rename
endif
TEST_WRAP = $(FAKE_SSH_CALLS:%=-Wl,--wrap=%) $(FAKE_FILE_CALLS:%=-Wl,--wrap=%)

# All test implementation files
TEST_IMPL_SRCS = $(filter-out $(NON_TEST_IMPL),$(wildcard tests/*.c))

# All source files, excluding non-test sources
APP_SRCS = $(filter-out $(NON_TEST_SRCS),$(SRCS))

TEST_SRCS = $(APP_SRCS) $(TEST_IMPL_SRCS)
TEST_TARGET = build/test_runner$(EXE)
TEST_OBJ_DIR = build/test

# Sanitizer switch.  `make test SAN=1` builds the suite with ASan, UBSan and
# LeakSanitizer into its own object directory and runner.  The overrides sit
# here so that they take effect BEFORE the stamps below are written.
SAN ?=
SAN_FLAGS =
ifeq ($(SAN),1)
ifeq ($(HOST_WINDOWS),yes)
$(error SAN=1 needs libasan, which MinGW gcc does not ship; run it on Linux)
endif
SAN_FLAGS = -fsanitize=address,undefined -fno-omit-frame-pointer -fsanitize-recover=all
TEST_OBJ_DIR = build/test-san
TEST_TARGET = build/test_runner_san$(EXE)
endif

# Objects go to $(TEST_OBJ_DIR)/<source path>.o (the path is kept, so
# src/core/x.c and tests/x.c never collide).  Recursive `=`, so an override
# of TEST_OBJ_DIR above takes effect.
TEST_OBJS = $(TEST_SRCS:%.c=$(TEST_OBJ_DIR)/%.o)

# Two stamps.  The .d files track headers, not flags, and TEST_CFLAGS changes
# with the host (-DNO_SSH_LIBS -Itests/stubs only without libssh2).
#   flags.stamp: compiler, flags and SAN; every object depends on it, so a
#                flag change rebuilds everything.
#   srcs.stamp:  the sorted source list; only the runner link depends on it,
#                so an added or dropped source compiles only what is new and
#                relinks.
TEST_FLAGS_STAMP = $(TEST_OBJ_DIR)/flags.stamp
TEST_SRCS_STAMP  = $(TEST_OBJ_DIR)/srcs.stamp
TEST_FLAGS_TEXT  = $(TEST_CC) | $(TEST_CFLAGS) | $(TEST_WRAP) $(TEST_LDFLAGS) | SAN=$(SAN)
TEST_SRCS_TEXT   = $(sort $(TEST_SRCS))

# $(call write-stamp,path,text): at parse time, create the directory and
# rewrite the file only when its text differs, so its mtime moves only on a
# real change.  Written only when a goal in STAMP_GOALS was asked for: the
# test and fuzz goals and the runner itself, $(TEST_TARGET) (read where it has
# its final value, after the SAN override).  Any other explicit file goal, say
# build/test/src/core/x.o, leaves the stamps alone: use `make test`.
# The current text is read with `cat`, not `$(file <...)`: GNU make 4.3's
# `$(file <)` sometimes keeps the trailing newline (it depends on the text's
# length), which made the stamp look changed on every run and rebuilt
# everything.
STAMP_GOALS = test fuzz fuzz-run fuzz-long $(TEST_TARGET)
define write-stamp
$(if $(filter $(STAMP_GOALS),$(MAKECMDGOALS)),$(shell mkdir -p $(dir $(1)))$(if $(subst $(2),,$(shell cat $(1) 2>/dev/null))$(subst $(shell cat $(1) 2>/dev/null),,$(2)),$(file >$(1),$(2))))
endef
$(call write-stamp,$(TEST_FLAGS_STAMP),$(TEST_FLAGS_TEXT))
$(call write-stamp,$(TEST_SRCS_STAMP),$(TEST_SRCS_TEXT))

# ── Fuzzing (libFuzzer, clang).  `make fuzz` builds one binary per target in
# tests/fuzz/; `make fuzz-run` replays the committed seed corpus once (no
# mutation, so it is deterministic: the pull-request job); `make fuzz-long`
# mutates for FUZZ_TIME seconds per target (the weekly job).  Corpus growth,
# logs and crash artifacts all stay under build/fuzz/; nothing is written
# into the tree.  The fuzz sources are not part of TEST_IMPL_SRCS.
#
# FUZZ_CC: the caller's, else the first of clang, clang-18, clang-17, clang-16
# on PATH (empty when none is installed).
ifeq ($(origin FUZZ_CC),undefined)
FUZZ_CC := $(firstword $(foreach c,clang clang-18 clang-17 clang-16,$(shell command -v $(c))))
endif
FUZZ_TIME    ?= 60
FUZZ_TARGETS = json jsonscan term exec_markers cmd_classify url runcmd aisse wavstream aisreply voicelist ansistrip
FUZZ_DIR     = build/fuzz
FUZZ_BINS    = $(FUZZ_TARGETS:%=$(FUZZ_DIR)/%)
FUZZ_CFLAGS  = $(TEST_CFLAGS) -Wno-ignored-attributes -Wno-unknown-warning-option
# The application objects are instrumented for coverage without the fuzzer
# main (fuzzer-no-link); each binary adds it at link time.  Undefined
# behaviour is a crash here, not a diagnostic.
FUZZ_OBJ_SAN = -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined
FUZZ_BIN_SAN = -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined
FUZZ_OBJS    = $(APP_SRCS:%.c=$(FUZZ_DIR)/obj/%.o)
# What a failing run prints from its log: the seed line, the first line of an
# ==PID==ERROR header (libFuzzer's own headers have a space: ==PID== ERROR),
# the stack frames and the summary.  Never the Base64 or
# hex dump of the input, nor the MS: mutation lines.
FUZZ_LOG_FILTER = ^INFO: Seed:|^==[0-9]+== ?(ERROR|WARNING)|^ *\#[0-9]+ 0x[0-9a-f]+ |^SUMMARY:

# The same two stamps as the test build: flags.stamp (compiler and flags) is a
# prerequisite of every object, srcs.stamp (the source list) only of the
# archive, which is rebuilt from scratch so a dropped source leaves no member.
FUZZ_FLAGS_STAMP = $(FUZZ_DIR)/obj/flags.stamp
FUZZ_SRCS_STAMP  = $(FUZZ_DIR)/obj/srcs.stamp
FUZZ_FLAGS_TEXT  = $(FUZZ_CC) | $(FUZZ_CFLAGS) | $(FUZZ_OBJ_SAN) | $(FUZZ_BIN_SAN) | $(TEST_LDFLAGS)
FUZZ_SRCS_TEXT   = $(sort $(APP_SRCS))
$(call write-stamp,$(FUZZ_FLAGS_STAMP),$(FUZZ_FLAGS_TEXT))
$(call write-stamp,$(FUZZ_SRCS_STAMP),$(FUZZ_SRCS_TEXT))


.PHONY: all clean test lint lint-gate debug release wintest selftest-wine fuzz fuzz-run fuzz-long seam-leak-check harness-exe

# ── Win32-only test harness: the icon renderer (GDI+) and the ConPTY
# backend (real pseudo-consoles, real child processes).  Runs directly on a
# Windows host, under Wine on Linux if available; otherwise prints a skip
# notice.  Kept separate from `test`, which never touches Win32.
#
# tests/test_notice_dlg_win.c stubs config_setting_keys(): config/config_model.c
# must not join WIN_TEST_SRCS while that stub exists.
# local_pty.c drags in the shell resolver, the ring, the emulator and the
# two small helpers they use -- term_process() is what the ConPTY bytes are
# drained into, exactly as the app does it.
WIN_TEST_CC      = x86_64-w64-mingw32-gcc
WIN_TEST_TARGET  = build/win/test_runner.exe
WIN_TEST_RES     = build/win/test_runner_res.o
WIN_TEST_SRCS    = src/ui/icons.c src/ui/local_pty.c \
                   src/core/local_shell.c src/core/pty_ring.c \
                   src/core/string_utils.c src/core/session_log.c src/core/shell_prompt.c \
                   src/core/xmalloc.c \
                   src/term/buffer.c src/term/parser.c src/term/term.c src/core/mouse_report.c \
                   src/term/term_wide.c src/term/session_io.c src/core/unicode_width.c \
                   src/ui/renderer.c src/core/blink.c src/core/display_buffer.c \
                   src/core/paint_cover.c src/core/term_runs.c src/core/glyph_lack.c \
                   src/core/term_underline.c src/core/paint_poll.c src/core/render_stuck.c \
                   src/core/term_extract.c src/core/term_origin.c src/core/origin_bar.c \
                   src/core/siphash.c src/core/ns_random.c \
                   src/core/dlog.c src/core/dlog_format.c src/core/dlog_files.c \
                   src/core/dlog_types.c src/core/dlog_snapshot.c src/core/dlog_sys.c \
                   src/core/private_file.c src/core/log_open_error.c tests/test_private_file_win.c \
                   src/ui/md_render.c src/ui/ns_draw.c src/core/text_runs.c \
                   src/core/md_table.c src/core/theme.c src/core/ui_theme.c \
                   src/core/term_colors.c \
                   src/core/ns_scale.c src/core/ns_type.c src/core/cmd_policy.c \
                   src/ui/chat_listview.c src/ui/clipboard.c tests/test_clipboard_win.c src/ui/ns_font.c \
                   src/core/chat_msg.c src/core/ai_settings_text.c src/core/ai_settings_decide.c src/core/ai_settings.c src/core/ai_settings_tool.c src/core/app_font.c src/core/log_format.c src/core/utf8_cut.c src/core/chat_copy.c src/core/chat_exec.c \
                   src/core/chat_turn.c \
                   src/core/exec_scan.c \
                   src/core/md_blocks.c src/core/ns_layout.c src/core/ns_key.c src/core/ns_hover.c \
                   src/core/stick_scroll.c src/core/ai_panel_layout.c \
                   src/core/ai_panel_states.c src/core/chat_activity.c \
                   src/core/tool_decision.c src/core/thinking_mode.c \
                   src/core/main_chords.c src/core/chat_cursor.c \
                   tests/test_icons.c tests/test_local_pty.c tests/test_renderer_wide_win.c tests/test_origin_margin_win.c tests/conpty_expect.c \
                   tests/test_md_render_win.c tests/test_chat_select_win.c \
                   src/ui/pw_reveal.c src/core/pw_reveal_state.c src/ui/pw_prompt.c src/ui/dwm_util.c \
                   src/core/pw_prompt_layout.c \
                   tests/test_pw_reveal_win.c \
                   src/ui/telnet_io.c src/core/telnet_proto.c src/core/telnet_login.c \
                   src/core/telnet_session.c src/core/telnet_status.c \
                   tests/test_telnet_io_win.c \
                   src/ui/ns_tip.c tests/test_ns_tip_win.c src/ui/ns_label.c tests/test_ns_label_win.c src/ui/ns_show.c tests/test_ns_show_win.c \
                   src/ui/ns_check.c src/core/ns_check_geom.c tests/test_ns_check_win.c \
                   src/ui/admin_pty.c src/core/admin_shell.c src/ui/local_shell_probe.c tests/test_admin_pty_win.c \
                   src/core/settings_help.c src/core/settings_layout.c src/core/settings_pages.c \
                   src/ui/notice_dlg.c src/core/notice.c src/core/notice_layout.c src/core/opt_feature.c \
                   src/core/winhttp_open.c src/core/ai_gate.c tests/test_winhttp_open_win.c \
                   tests/test_notice_dlg_win.c \
                   src/ui/thread_join.c src/core/ai_netcancel.c src/core/net_guard.c src/core/paste_filter.c src/core/dll_record.c tests/test_ai_netcancel_win.c \
                   tests/test_settings_label_win.c \
                   src/ui/voice_audio_win.c src/core/wav.c src/core/voice_vad.c src/core/voice_listen.c src/core/voice_playq.c src/core/voice_stretch.c src/core/voice_speed.c tests/test_voice_audio_win.c tests/test_voice_render_win.c \
                   src/ui/voice_stt_win.c src/ui/ai_http_win.c src/core/ai_http.c src/core/voice_stt.c src/core/json_scan.c src/core/voice_lang.c src/core/voice_gate.c \
                   src/core/voice_config.c src/core/base64.c src/core/json_validate.c src/config/json_parser.c src/config/json_tokenizer.c src/core/vector.c \
                   tests/test_ai_http_chat_win.c src/core/ai_stream_end.c \
                   tests/test_voice_stt_win.c src/ui/voice_net_win.c tests/test_voice_net_win.c src/core/voice_ptt.c tests/test_voice_ptt_win.c \
                   src/ui/voice_ws_win.c tests/test_voice_ws_win.c tests/ws_loopback_win.c tests/http_loopback_win.c \
                   src/ui/voice_live_win.c src/core/voice_live.c src/core/voice_resample.c src/core/voice_sgate.c src/core/voice_ledger.c tests/test_voice_live_win.c src/ui/voice_lock_win.c tests/test_voice_lock_win.c \
                   src/ui/ai_approval_menu_win.c src/core/ai_approval_menu.c tests/test_ai_approval_menu_win.c src/ui/ns_slider.c src/core/ns_slider_math.c tests/test_ns_slider_win.c src/core/voice_level.c tests/test_ns_draw_level_meter_win.c tests/test_ns_draw_key_win.c \
                   src/ui/voice_tts_win.c src/ui/voice_voices_win.c src/core/voice_speak.c src/core/voice_voices.c tests/test_voice_tts_win.c \
                   src/ui/voice_conv_win.c src/core/voice_conv.c src/core/voice_echo.c src/core/voice_transcript.c tests/test_voice_conv_win.c \
                   src/ui/voice_aispeech_win.c src/core/voice_aispeech.c src/core/voice_ais_shapes.c src/core/hex.c src/core/voice_wavstream.c src/core/sse_line.c src/core/voice_lists.c src/ui/voice_lists_win.c src/ui/voice_combo_utf8.c tests/test_voice_aispeech_win.c \
                   src/ui/voice_read_win.c src/core/voice_read.c tests/test_voice_read_win.c \
                   src/core/grapheme.c src/core/selection.c src/core/text_lines.c src/ui/ai_input_text.c tests/test_ai_input_text_win.c \
                   src/core/chat_rebuild.c src/core/cmd_run_log.c src/core/cmd_batch.c src/core/chat_approval.c src/core/ai_prompt.c src/core/ai_agentic.c src/core/ai_conv_guard.c src/core/ai_data_block.c src/core/ai_tools.c src/core/cmd_classify.c src/core/cmd_classify_args.c src/core/cmd_classify_db.c src/core/cmd_classify_device.c src/core/cmd_classify_forms.c src/core/cmd_classify_linux.c src/core/cmd_classify_pipe.c src/core/cmd_classify_sens.c src/core/cmd_classify_sens_cmds.c src/core/cmd_classify_sens_dirs.c src/core/cmd_classify_sens_expand.c src/core/cmd_classify_sens_flow.c src/core/cmd_classify_sens_unc.c src/core/cmd_classify_winquote.c src/core/cmd_classify_fed.c src/core/cmd_classify_shell.c src/core/cmd_classify_tables.c src/core/cmd_classify_token.c src/core/cmd_netrules.c src/core/cmd_netrules_cisco.c src/core/cmd_netrules_aruba.c src/core/cmd_netrules_paloalto.c src/core/cmd_netrules_fortinet.c src/core/cmd_secret_rules.c src/core/cmd_callout.c src/core/run_command.c src/core/dlog_query.c \
                   src/crypto/crypto.c src/crypto/crypto_dpapi.c tests/test_crypto_dpapi_win.c \
                   src/ui/ai_chat.c src/ui/ai_chat_dispatch.c src/ui/ai_chat_input.c src/ui/ai_chat_send.c src/ui/ai_chat_status.c src/ui/ai_chat_stream.c src/ui/ai_chat_undo.c src/ui/ai_chat_view.c src/ui/ai_chat_voice.c \
                   src/core/ai_stream.c src/core/worker_life.c src/core/ai_header_layout.c src/core/ai_send_window.c src/core/cmd_dispatch.c src/core/dispatch_alt_stall.c src/core/dispatch_line_clear.c src/core/edit_scroll.c src/core/ns_motion.c src/core/profile_kind.c src/core/ui_demo.c tests/test_ai_panel_win.c \
                   tests/test_watchdog.c \
                   tests/win_runner.c
WIN_TEST_CFLAGS  = -std=c11 -Wall -Wextra -Werror -Wpedantic -Wshadow \
                   -Wformat=2 -Wconversion -Wno-format-truncation $(FMT_FIX) \
                   -Isrc -Isrc/core -Isrc/config -Isrc/crypto \
                   $(DEP_INC) -Isrc/term -Isrc/ssh -Isrc/ui -Itests
WIN_TEST_LDFLAGS = $(DEP_LIB) -lcrypto -lgdiplus -lgdi32 -luser32 -lcomctl32 -lws2_32 -lwinhttp -lole32 -lcrypt32 -lwtsapi32 -lwinmm -lcomdlg32 -lshlwapi

# ── The WAV-injection seam (spec 2026-11-24, section 12; plan Task 16). A harness-only build
# reads --voice-wav=<file> in place of the microphone; the code is under
# #ifdef NS_VOICE_WAV_SEAM and carries the marker strings below. The release exe must never
# hold them: seam-leak-check compiles the three files that hold the seam with the release
# flags to assembly (-fno-lto, so the literals are visible) and fails on a marker;
# `release` runs the same grep over the linked exe before UPX packs it. Forcing the seam on
# (make seam-leak-check SEAM_CHECK_DEFS=-DNS_VOICE_WAV_SEAM) must fail.
SEAM_DIR        = build/seamcheck
SEAM_CHECK_DEFS =
SEAM_CHECK_SRCS = src/core/cli_args.c src/ui/voice_audio_win.c src/ui/admin_pty.c src/main.c
SEAM_MARKERS    = ns-voice-wav-seam|--voice-wav|NUTSHELL_ADMIN_SEAM

seam-leak-check:
	@rm -rf $(SEAM_DIR); mkdir -p $(SEAM_DIR)
	@for f in $(SEAM_CHECK_SRCS); do \
		$(CC) $(CFLAGS) -fno-lto $(SEAM_CHECK_DEFS) -S $$f -o $(SEAM_DIR)/`basename $$f .c`.s || exit 1; \
	done
	@if grep -E -q '$(SEAM_MARKERS)' $(SEAM_DIR)/*.s; then \
		echo "FAIL: the WAV-injection seam is compiled into the release flags"; \
		grep -E -l '$(SEAM_MARKERS)' $(SEAM_DIR)/*.s; exit 1; \
	else echo "seam-leak-check: ok (no seam in $(SEAM_CHECK_SRCS))"; fi

# The harness exe: every source recompiled with -DNS_VOICE_WAV_SEAM and -DNS_ADMIN_SEAM (an
# administrator shell without the prompt, src/ui/admin_pty.c) into its own object
# directory, linked to build/win/nutshell-it.exe (git-ignored, never UPX-packed, never
# committed). It touches neither the release objects nor build/win/nutshell.exe.
IT_DIR     = build/win/it-obj
IT_TARGET  = $(BUILD_DIR)/nutshell-it.exe
IT_OBJS    = $(addprefix $(IT_DIR)/,$(OBJS))

harness-exe: $(IT_TARGET)

$(IT_TARGET): $(IT_OBJS) $(DELAY_LIBS)
	@mkdir -p $(dir $@)
	$(CC) $(IT_OBJS) -o $@ $(LDFLAGS)

$(IT_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DNS_VOICE_WAV_SEAM -DNS_ADMIN_SEAM -c $< -o $@

$(IT_DIR)/%.o: %.rc
	@mkdir -p $(dir $@)
	$(WINDRES) -Isrc/ui $< $@

all: $(TARGET)

release: $(TARGET)
	@command -v strings >/dev/null 2>&1 || { echo 'FAIL: strings is not installed, so the WAV seam check cannot run'; exit 1; }
	@! strings -a $(TARGET) | grep -E -q '$(SEAM_MARKERS)' || { echo 'FAIL: the WAV seam is in $(TARGET)'; exit 1; }
	upx --best --lzma $(TARGET)

$(TARGET): $(OBJS) $(DELAY_LIBS)
	@mkdir -p $(dir $@)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.rc
	$(WINDRES) -Isrc/ui $< $@

# The stamps exist from parse time; the empty rule only keeps make from
# failing obscurely if one is ever missing (a missing stamp rebuilds).
$(TEST_FLAGS_STAMP) $(TEST_SRCS_STAMP): ;

$(TEST_OBJ_DIR)/%.o: %.c $(TEST_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_CFLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

$(TEST_TARGET): $(TEST_OBJS) $(TEST_SRCS_STAMP)
	@mkdir -p $(dir $@)
	$(TEST_CC) $(TEST_OBJS) -o $@ $(TEST_WRAP) $(TEST_LDFLAGS) $(SAN_FLAGS)

test: $(TEST_TARGET)
	./$(TEST_TARGET)

# -MMD leaves system headers out of the .d files: a changed system header
# (an OpenSSL upgrade, say) needs `make clean`.
-include $(TEST_OBJS:.o=.d)

# ── Fuzz targets (see the variables above) ─────────────────────────────────
ifeq ($(HOST_WINDOWS),yes)
fuzz fuzz-run fuzz-long:
	@echo "[skip] fuzzing needs clang's libFuzzer; not available under MSYS2"
else ifeq ($(FUZZ_CC),)
fuzz fuzz-run fuzz-long:
	@echo "no clang found (tried clang clang-18 clang-17 clang-16); install one or set FUZZ_CC=" >&2; exit 1
else
$(FUZZ_FLAGS_STAMP) $(FUZZ_SRCS_STAMP): ;

$(FUZZ_DIR)/obj/%.o: %.c $(FUZZ_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $(FUZZ_OBJ_SAN) -MMD -MP -c $< -o $@

$(FUZZ_DIR)/libnutshell.a: $(FUZZ_OBJS) $(FUZZ_SRCS_STAMP)
	@mkdir -p $(dir $@)
	rm -f $@
	ar rcs $@ $(FUZZ_OBJS)

$(FUZZ_BINS): $(FUZZ_DIR)/%: tests/fuzz/fuzz_%.c $(FUZZ_DIR)/libnutshell.a $(FUZZ_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(FUZZ_CFLAGS) $(FUZZ_BIN_SAN) $< $(FUZZ_DIR)/libnutshell.a -o $@ $(TEST_LDFLAGS)

-include $(FUZZ_OBJS:.o=.d)

fuzz: $(FUZZ_BINS)

# $(call fuzz-loop,extra libFuzzer flags,corpus directories): run every
# target, the log going to a file (a crash prints its input, and the logs of
# a public repository must not).  Each run's status is captured, the log is
# filtered, and the first failure stops the loop.  $$n is the shell loop
# variable, so a directory list may mention it.  POSIX sh only.
define fuzz-loop
@mkdir -p $(FUZZ_DIR)/log $(FUZZ_DIR)/crashes
@for n in $(FUZZ_TARGETS); do \
	t0=$$(date +%s); \
	$(FUZZ_DIR)/$$n -timeout=10 -artifact_prefix=$(FUZZ_DIR)/crashes/$$n- $(1) $(2) >$(FUZZ_DIR)/log/$$n.log 2>&1; \
	rc=$$?; \
	grep -E '$(FUZZ_LOG_FILTER)' $(FUZZ_DIR)/log/$$n.log || true; \
	if [ $$rc -ne 0 ]; then \
		echo "fuzz $$n: FAILED (exit $$rc); details in $(FUZZ_DIR)/log/$$n.log"; \
		exit 1; \
	fi; \
	echo "fuzz $$n: ok in $$(( $$(date +%s) - t0 )) s"; \
done
endef

# Deterministic: every committed seed once, no mutation, nothing written.
fuzz-run: fuzz
	$(call fuzz-loop,-runs=0,tests/fuzz/corpus/$$n/)

# Mutating: new inputs land in the first directory, under build/.
fuzz-long: fuzz
	@for n in $(FUZZ_TARGETS); do mkdir -p $(FUZZ_DIR)/corpus/$$n; done
	$(call fuzz-loop,-max_total_time=$(FUZZ_TIME),$(FUZZ_DIR)/corpus/$$n/ tests/fuzz/corpus/$$n/)
endif

wintest:
	@mkdir -p $(BUILD_DIR)
	$(WINDRES) -Itests tests/win_runner.rc $(WIN_TEST_RES)
	$(WIN_TEST_CC) $(WIN_TEST_CFLAGS) $(WIN_TEST_SRCS) $(WIN_TEST_RES) -o $(WIN_TEST_TARGET) $(WIN_TEST_LDFLAGS)
ifeq ($(HOST_WINDOWS),yes)
	./$(WIN_TEST_TARGET)
else
	@if command -v wine >/dev/null 2>&1; then \
		wine $(WIN_TEST_TARGET); \
	else \
		echo "[skip] wine not installed — built $(WIN_TEST_TARGET) but cannot run"; \
	fi
endif

# ── The real exe under Wine: nutshell.exe -nc --self-report=report.txt writes
# every DLL Nutshell's own code asked Windows for (the delay-load hook and
# the run-time LoadLibraryExW sites) and the process module list, then exits.
# With the AI assistant off winhttp.dll, riched20.dll and msftedit.dll must
# never have been requested; with it on (the control) riched20.dll,
# msftedit.dll and winhttp.dll (one session opened and closed) must have
# been. Three runs: off (AI off, voice ticked in the file: the dependency keeps
# it off, so no mmdevapi.dll), voiceoff (AI on, voice off) and on (both on:
# mmdevapi.dll must have been requested), plus conv, sapi, ai and dictai (Dictation,
# AI speech configured, nothing pressed, -nc so no AI panel: an idle launch
# creates no speech context and requests neither sapi.dll nor wtsapi32.dll; AI
# speech contexts take no ledger entry, so voice-speech-contexts is the only line
# that would show one; that a press alone starts speech is proven by the
# voice_read_win unit tests, not by this run). Uses $(TARGET) as it stands: a UPX-packed exe
# (make release) works as well as an unpacked one. A private Wine prefix
# keeps the shared ~/.wine untouched; the first run takes a minute.
SELFTEST_DIR    = build/selftest
SELFTEST_PREFIX = $(abspath build/wineprefix)

selftest-wine: $(TARGET)
	@if ! command -v wine >/dev/null 2>&1 || ! command -v xvfb-run >/dev/null 2>&1; then \
		echo "[skip] selftest-wine needs wine and xvfb-run"; \
	else \
		set -e; \
		for m in off voiceoff on conv sapi ai dictai; do \
			rm -rf $(SELFTEST_DIR)/$$m; mkdir -p $(SELFTEST_DIR)/$$m; \
			cp $(TARGET) $(SELFTEST_DIR)/$$m/nutshell.exe; \
			case $$m in \
			off) sed 's/"voice_enabled": false/"voice_enabled": true/' tests/selftest/nutshell-ai-off.config > $(SELFTEST_DIR)/$$m/nutshell.config; \
				grep -q '"voice_enabled": true' $(SELFTEST_DIR)/$$m/nutshell.config \
					|| { echo "FAIL: the off config does not tick voice (the sed matched nothing)"; exit 1; } ;; \
			voiceoff) cp tests/selftest/nutshell-ai-on.config $(SELFTEST_DIR)/$$m/nutshell.config ;; \
			on) cp tests/selftest/nutshell-voice-on.config $(SELFTEST_DIR)/$$m/nutshell.config ;; \
			conv|sapi) cp tests/selftest/nutshell-voice-conv.config $(SELFTEST_DIR)/$$m/nutshell.config ;; \
			ai) cp tests/selftest/nutshell-voice-ai.config $(SELFTEST_DIR)/$$m/nutshell.config ;; \
			dictai) sed 's/"voice_mode": "conversation"/"voice_mode": "dictation"/' tests/selftest/nutshell-voice-ai.config > $(SELFTEST_DIR)/$$m/nutshell.config; \
				grep -q '"voice_mode": "dictation"' $(SELFTEST_DIR)/$$m/nutshell.config \
					|| { echo "FAIL: the dictai config is not Dictation (the sed matched nothing)"; exit 1; } ;; \
			esac; \
			extra=; [ $$m = sapi ] && extra=--self-report-sapi; \
			( cd $(SELFTEST_DIR)/$$m && WINEPREFIX=$(SELFTEST_PREFIX) WINEDEBUG=-all \
				timeout 120 xvfb-run -a wine nutshell.exe -nc --self-report=report.txt $$extra ); \
			sh tests/selftest/check.sh $$m $(SELFTEST_DIR)/$$m/report.txt; \
		done; \
	fi

clean:
	rm -f $(OBJS) $(TARGET) $(TEST_TARGET) $(WIN_TEST_TARGET) $(DETECT_OUT) *.o tests/*.o
	rm -f build/test_runner$(EXE) build/test_runner_san$(EXE)
	rm -rf build/test build/test-san build/fuzz
	rm -rf $(DELAY_LIB_DIR)

lint:
	cppcheck --enable=warning,style,performance,portability --inline-suppr --std=c11 src/

LINT_GATE_SRC ?= src/
LINT_JOBS := $(shell nproc 2>/dev/null || echo 1)

lint-gate:
	cppcheck --enable=warning,performance,portability --error-exitcode=1 --inline-suppr --std=c11 -q -j$(LINT_JOBS) $(LINT_GATE_SRC)
