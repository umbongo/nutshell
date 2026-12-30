# 80-local-shell.ps1 -- the local shell (docs/superpowers/specs/
# 2026-09-22-local-shell-design.md section 8, the `local_shell` gate case).
# Dot-sourced by Run-Integration.ps1; depends on its Invoke-Case/Assert-True/
# $Artifacts/$results and on NutshellIT.psm1's posted-input helpers.
#
# This is the one case in the suite that needs no SSH host at all: it
# launches with --local, which starts a session from a transient local
# profile without looking any saved name up, so whatever New-NutshellTestEnv
# wrote into nutshell.config is irrelevant to it. It still needs -HostName /
# -User / -KeyPath on the command line, because the driver validates them
# before any case runs.

function Get-NutshellNewestLog {
    <# The most recently written .log in the session's log directory, or $null.
       Reconnecting closes the old session log and opens a new one, so a case
       that reconnects cannot keep using $Session.Log. #>
    param([Parameter(Mandatory)] $Session)
    $f = Get-ChildItem -Path $Session.Env.Logs -Filter *.log -ErrorAction SilentlyContinue |
         Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($f) { return $f.FullName }
    return $null
}

function Wait-NutshellPowerShellPrompt {
    <# Like Wait-NutshellShell, but for a "PS <path>> " prompt instead of a
       bash-style "$"/"#" one -- Wait-NutshellShell's '[$#]\s*$' pattern never
       matches PowerShell's prompt, which ends in ">". Presses Enter (posted)
       until the pattern shows up in the log. Throws on timeout. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 30)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        Send-NutshellKey -Session $Session -Key Enter -SettleMs 700
        if ((Get-NutshellLogText -Session $Session) -match 'PS [A-Za-z]:\\[^\r\n]*>\s*$') { return }
    }
    throw "no PowerShell prompt within ${TimeoutSec}s (still starting, or the shell field did not launch powershell.exe)"
}

function Assert-NutshellCtrlCInterrupts {
    <# Ctrl+C ends a running Start-Sleep in a PowerShell tab, and the shell goes on.
       Needs logging on and a prompt. #>
    param([Parameter(Mandatory)] $Session)
    Send-NutshellLine -Session $Session -Line "Start-Sleep 30"
    Start-Sleep -Milliseconds 1000
    Send-NutshellChord -Session $Session -Key C -Ctrl -SettleMs 500
    $n3 = Get-Random -Minimum 1000 -Maximum 8999
    $n4 = $n3 + 1
    $out3 = "PSC1_$n3"
    $out4 = "PSC2_$n4"
    Send-NutshellLine -Session $Session -Line ('Write-Output ("PSC1_" + {0})' -f $n3)
    Assert-True (Wait-NutshellLog -Session $Session -Pattern ([regex]::Escape($out3)) -TimeoutSec 5) `
        "shell did not return within 5s: Ctrl+C did not interrupt Start-Sleep 30"
    Send-NutshellLine -Session $Session -Line ('Write-Output ("PSC2_" + {0})' -f $n4)
    Assert-True (Wait-NutshellLog -Session $Session -Pattern ([regex]::Escape($out4)) -TimeoutSec 5) `
        "the shell did not run a second command after the interrupt"
}

function Invoke-IgnoringCtrlC {
    <# Run $Body with this process ignoring Ctrl+C, which every program it starts
       inherits, as when Nutshell is started from Git Bash. Afterwards it is off,
       whatever it was before (Windows does not say), for the cases after it too. #>
    param([Parameter(Mandatory)] [scriptblock] $Body)
    Assert-True ([NutshellNative]::SetConsoleCtrlHandler([IntPtr]::Zero, $true)) "could not make this process ignore Ctrl+C"
    try { & $Body } finally { [NutshellNative]::SetConsoleCtrlHandler([IntPtr]::Zero, $false) | Out-Null }
}

# ---- local_shell: --local runs a shell, exits, and reconnects ------------------
# The automatic search picks PowerShell first (2026-09-24 hardening: busybox
# removed, installed shells detected -- PowerShell 7, else Windows
# PowerShell, else Git bash, else MSYS2, else cmd.exe, in that order), and
# Windows PowerShell ships with every live Windows install, so this is
# effectively always a PowerShell session now.
Invoke-Case "local_shell" @{} {
    param($s)

    # 1. A shell is running and its bytes reach the terminal.
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellPowerShellPrompt -Session $s
    $marker = "nutshell-" + (Get-Random -Minimum 100000 -Maximum 999999)
    Send-NutshellLine -Session $s -Line ("Write-Output " + $marker)
    Assert-True (Wait-NutshellLog -Session $s -Pattern ([regex]::Escape($marker)) -TimeoutSec 15) `
        "the local shell never echoed '$marker' into the session log -- no shell, or its output is not reaching the terminal"

    # RECONNECT_MARKER is built inside the command, so the echoed command line
    # never holds the literal; only the output does. After the reconnect the
    # old screen stays (conpty-anchor spec 3.5), so Select All + Copy must
    # still hold it, exactly once.
    Send-NutshellLine -Session $s -Line 'Write-Output ("RECONNECT_" + "MARKER")'
    Assert-True (Wait-NutshellLog -Session $s -Pattern "RECONNECT_MARKER" -TimeoutSec 15) `
        "the local shell never printed RECONNECT_MARKER"

    # Write-Output ("pid-" + $PID): proof the shell is really expanding a
    # variable, not a remote host echoing a literal.
    Send-NutshellLine -Session $s -Line 'Write-Output ("pid-" + $PID)'
    Assert-True (Wait-NutshellLog -Session $s -Pattern "pid-\d+" -TimeoutSec 15) `
        "the local shell did not expand `$PID -- 'Write-Output (`"pid-`" + `$PID)' produced no pid-<number>"

    # 2. `exit` ends the shell. window.c writes "[Connection Closed]" into the
    #    *terminal* on EOF, not through the transport, so it never reaches the
    #    session log -- the log is the oracle here, so the evidence is that
    #    nothing typed afterwards reaches it any more: with io.ctx cleared,
    #    WM_CHAR has nowhere to write.
    Send-NutshellLine -Session $s -Line "exit"
    Start-Sleep -Seconds 2
    $gone = "gone-" + (Get-Random -Minimum 100000 -Maximum 999999)
    Send-NutshellLine -Session $s -Line ("Write-Output " + $gone)
    Assert-True (-not (Wait-NutshellLog -Session $s -Pattern ([regex]::Escape($gone)) -TimeoutSec 5)) `
        "the shell was still echoing after 'exit' -- the session did not end"
    $oldLog = $s.Log

    # 3. Reconnect. The status dot's click and the File > Disconnect menu item
    #    are the same handler (on_status_click, reached from IDM_FILE_DISCONNECT
    #    with the tab's current status), so a posted WM_COMMAND is the whole
    #    gesture -- no foreground window needed.
    #
    #    The absence of a dialog is itself the proof that the tab really is
    #    DISCONNECTED: that same command on a CONNECTED tab puts up
    #    "Disconnect this session?" and waits. On a DISCONNECTED one it
    #    re-spawns, and a local profile has no host, no password and no
    #    host-key prompt, so nothing should appear.
    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 1500
    $dlg = Wait-NutshellDialog -Session $s -TimeoutSec 2
    Assert-True ($dlg -eq [IntPtr]::Zero) `
        "a dialog appeared instead of a silent reconnect -- either the tab was still CONNECTED (so 'exit' did not disconnect it) or the local path is prompting for something"

    # Reconnecting closed the old session log and did not open a new one --
    # the same as the SSH path, which only auto-opens one when the
    # logging_enabled setting is on, and this test config leaves it off (the
    # harness turns logging on per session through the File menu instead).
    # So turn it on again; the new file is proof in itself that the tab is
    # live again, since on_log_toggle names it after the profile.
    $newLog = Start-NutshellLogging -Session $s
    Assert-True ($newLog -ne $oldLog) `
        "logging after reconnect reused the old file '$oldLog' -- the first session's log was never closed"

    Wait-NutshellPowerShellPrompt -Session $s -TimeoutSec 30
    $marker2 = "again-" + (Get-Random -Minimum 100000 -Maximum 999999)
    Send-NutshellLine -Session $s -Line ("Write-Output " + $marker2)
    Assert-True (Wait-NutshellLog -Session $s -Pattern ([regex]::Escape($marker2)) -TimeoutSec 15) `
        "the re-spawned local shell did not echo '$marker2' -- reconnect produced no working shell"

    # 4. The reconnect keeps the old screen: Edit > Select All and Edit > Copy
    #    (2012, 2010) hold RECONNECT_MARKER exactly once.
    Set-Clipboard -Value "nutshell-no-selection"
    Send-NutshellCommand -Session $s -Id 2012 -SettleMs 500
    Send-NutshellCommand -Session $s -Id 2010 -SettleMs 500
    $screen = Get-Clipboard -Raw
    if ($null -eq $screen) { $screen = "" }
    $kept = [regex]::Matches([string]$screen, "RECONNECT_MARKER").Count
    Assert-True ($kept -eq 1) `
        "after the reconnect the screen holds RECONNECT_MARKER $kept times, expected exactly once -- the old screen was lost or doubled"

    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_shell.png") | Out-Null
    "--local ran a shell (Write-Output + `$PID expansion), exit ended it (nothing echoed after), reconnect re-spawned it silently into a fresh log and echoed again, and kept the old screen (RECONNECT_MARKER once)"
} -ExtraArgs @("--local")

# ---- local_shell_powershell: a saved local profile whose shell is PowerShell ---
# Unlike local_shell (--local, transient profile, no shell override -> the
# automatic search, PowerShell too as of 2026-09-24), this connects by name
# (-sn ps) to a saved profile of kind "local" whose shell field is
# "powershell.exe -NoLogo" -- a bare executable name with no path, resolved
# safely against System32 by local_shell_resolve_bare() (src/config/loader.c's
# profile loader reads both fields; --local never sets a shell override, so
# this is the only way to exercise that resolution through the full UI). The
# profile is injected via New-NutshellTestEnv's -ExtraProfiles (passed through
# Invoke-Case), which appends it after the generated SSH profile without
# touching that profile or any other case's config.
#
# This case checks terminal behaviour only -- the prompt appearing, a paste
# running both lines, Ctrl+C, and exit -- and would still pass with the
# command-classifier holes fix and the PowerShell-examples system-prompt
# change (both v1.2.9) reverted: neither one touches what this case drives
# through the UI. Those two are covered by tests/test_cmd_classify.c and
# tests/test_ai_prompt.c instead.

Invoke-Case "local_shell_powershell" @{ paste_confirm = $false } {
    param($s)

    # 1. PowerShell starts and its prompt appears.
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellPowerShellPrompt -Session $s
    Assert-True ((Get-NutshellLogText -Session $s) -match 'PS [A-Za-z]:\\[^\r\n]*>') `
        "no 'PS <path>>' prompt in the session log after startup"

    # 2. A two-line paste runs both lines. Each marker is computed inside the
    #    pasted command (Write-Output ("PSPn_" + <number>)) so its output text
    #    never appears as a literal substring of the echoed command line --
    #    only the command's actual stdout can satisfy the pattern.
    $n1 = Get-Random -Minimum 1000 -Maximum 8999
    $n2 = $n1 + 1
    $out1 = "PSP1_$n1"
    $out2 = "PSP2_$n2"
    $line1 = 'Write-Output ("PSP1_" + {0})' -f $n1
    $line2 = 'Write-Output ("PSP2_" + {0})' -f $n2
    # window_paste.c's paste_chunk_write turns each "\n" of a local paste into "\r",
    # the key that submits a line in PowerShell. The trailing "`r`n" is part of
    # the clipboard text on purpose: without it the second line is typed but
    # never submitted, the same as in any terminal.
    Set-Clipboard -Value ($line1 + "`r`n" + $line2 + "`r`n")
    # Ctrl+V is decided in WM_KEYDOWN via GetKeyState, same as
    # paste_without_confirmation -- see that case's comment.
    Send-NutshellChord -Session $s -Key V -Ctrl -SettleMs 800
    # No Enter is pressed here. Had PSReadLine turned on bracketed paste
    # (ESC[?2004h), window_paste.c would wrap the paste in ESC[200~ ... ESC[201~ and
    # PSReadLine would hold both lines in one edit buffer waiting for a real
    # Enter -- so both outputs appearing unaided is also the evidence that it
    # does not, under ConPTY.
    Assert-True (Wait-NutshellLog -Session $s -Pattern ([regex]::Escape($out1)) -TimeoutSec 8) `
        "the pasted first line never produced its output ($out1)"
    Assert-True (Wait-NutshellLog -Session $s -Pattern ([regex]::Escape($out2)) -TimeoutSec 8) `
        "the pasted second line never produced its output ($out2) -- its '\r' did not submit it"

    # 3. Ctrl+C interrupts a running command.
    Assert-NutshellCtrlCInterrupts -Session $s

    # 4. `exit` ends the session -- same technique as local_shell step 2: the
    #    log is the oracle, so the evidence is that nothing typed afterwards
    #    reaches it.
    Send-NutshellLine -Session $s -Line "exit"
    Start-Sleep -Seconds 2
    $gone = "PSGONE_" + (Get-Random -Minimum 100000 -Maximum 999999)
    Send-NutshellLine -Session $s -Line ("echo " + $gone)
    Assert-True (-not (Wait-NutshellLog -Session $s -Pattern ([regex]::Escape($gone)) -TimeoutSec 5)) `
        "the shell was still echoing after 'exit' -- the session did not end"

    # A posted IDM_FILE_DISCONNECT with no dialog is proof the tab is
    # DISCONNECTED (same command on a CONNECTED tab prompts first) -- mirrors
    # local_shell step 3; no reconnect needed here.
    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 1500
    $dlg = Wait-NutshellDialog -Session $s -TimeoutSec 2
    Assert-True ($dlg -eq [IntPtr]::Zero) `
        "a dialog appeared on IDM_FILE_DISCONNECT -- the tab was still CONNECTED, so 'exit' did not end the PowerShell session"

    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_shell_powershell.png") | Out-Null
    "PowerShell prompt appeared; two-line paste ran both lines with no extra Enter; Ctrl+C interrupted Start-Sleep 30; exit ended the session with no dialog on disconnect"
} -ExtraArgs @("-sn", "ps") -ExtraProfiles @(@{ name = "ps"; kind = "local"; shell = "powershell.exe -NoLogo" })

# ---- local_shell_ctrl_c_inherited: started by a program that ignores Ctrl+C ----
Invoke-IgnoringCtrlC {
    Invoke-Case "local_shell_ctrl_c_inherited" @{} {
        param($s)
        Start-NutshellLogging -Session $s | Out-Null
        Wait-NutshellPowerShellPrompt -Session $s
        Assert-NutshellCtrlCInterrupts -Session $s
        "Ctrl+C interrupted Start-Sleep 30 although Nutshell was started ignoring Ctrl+C"
    } -ExtraArgs @("-sn", "ps") -ExtraProfiles @(@{ name = "ps"; kind = "local"; shell = "powershell.exe -NoLogo -NoProfile" })
}

# ---- local_reconnect_after_full_screen_program ---------------------------------
# The shell ends while a full-screen program's modes are set (the console passes
# them on), and the tab reconnects: an ordinary shell again, old text kept.
Invoke-Case "local_reconnect_after_full_screen_program" @{ debug_enabled = $true; debug_level_term = "trace"; debug_log_dir = "debuglogs" } {
    param($s)
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellPowerShellPrompt -Session $s
    Send-NutshellLine -Session $s -Line '1..60 | % { "OLD{0:D3}" -f $_ }' -SettleMs 1500
    $modes = '$e=[string][char]27; [Console]::Write("$e[?1049h$e[?1h$e[?2004h$e[?25l$e[1;5r$e[2;1HPAGE" + "TEXT$e[7m"); sleep 2; [Environment]::Exit(0)'
    Send-NutshellLine -Session $s -Line $modes -SettleMs 4000
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'term\.alt_screen\.enter' -TimeoutSec 5) `
        "the console did not pass the alternate screen on: the case proves nothing"
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'shell\.exit' -TimeoutSec 10) "the shell did not end"
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_reconnect-1-ended.png") | Out-Null

    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 1500      # a disconnected tab: reconnect
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellPowerShellPrompt -Session $s -TimeoutSec 30
    Send-NutshellLine -Session $s -Line '1..100 | % { "NEW{0:D3}" -f $_ }' -SettleMs 2500
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_reconnect-2-live.png") | Out-Null
    Set-Clipboard -Value "nutshell-no-selection"
    Send-NutshellCommand -Session $s -Id 2012 -SettleMs 500
    Send-NutshellCommand -Session $s -Id 2010 -SettleMs 500
    $text = [string](Get-Clipboard -Raw)
    $old = [regex]::Matches($text, 'OLD\d{3}').Count
    $new = [regex]::Matches($text, 'NEW\d{3}').Count
    $closed = [regex]::Matches($text, '\[Connection Closed\]').Count
    Assert-True ($old -eq 60) "the scrollback holds $old of the 60 lines from before the shell ended"
    Assert-True ($new -eq 100) "the scrollback holds $new of the 100 lines from after the reconnect"
    Assert-True ($closed -eq 1) "'[Connection Closed]' is there $closed times, expected once"
    "60 old and 100 new lines in the scrollback, '[Connection Closed]' once"
} -ExtraArgs @("--local")

# ---- local_resize_keeps_history: a drag-shrink and grow keep every line --------
# conpty-anchor spec 7.2. A local cmd tab (saved profile "cmd", since --local
# would pick PowerShell) prints 120 numbered lines and KEEP_MARKER; five quick
# shrinks and five quick grows must reflow top-anchored (term.resize
# anchor=top why=size) and only at the sizes sent to the ConPTY, at most two per
# burst (a reflow ahead of the send repeats lines), and lose no line. Edit > Select All covers the scrollback too, so the clipboard
# is the oracle for "every line once".
function Wait-NutshellCmdPrompt {
    <# Presses Enter (posted) until the log ends in a cmd "X:\path>" prompt. #>
    param([Parameter(Mandatory)] $Session, [int] $TimeoutSec = 30)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        Send-NutshellKey -Session $Session -Key Enter -SettleMs 700
        if ((Get-NutshellLogText -Session $Session) -match '[A-Za-z]:\\[^\r\n]*>\s*$') { return }
    }
    throw "no cmd prompt within ${TimeoutSec}s (still starting, or the shell field did not launch cmd.exe)"
}

function Get-NutshellResizeEvents {
    <# The debug log's term.resize lines with why=size, as objects
       (Rows, Cols, ScrollBefore = lines_before - rows_before, Scroll = lines - rows). #>
    param([Parameter(Mandatory)] $Session)
    $out = @()
    foreach ($l in ((Get-NutshellDebugLogText -Session $Session) -split "`n")) {
        if ($l -notmatch ' term\.resize ' -or $l -notmatch 'anchor=(\w+)' ) { continue }
        $anchor = $Matches[1]
        if ($l -notmatch 'why=size') { continue }
        if ($l -notmatch '\brows_before=(\d+) rows=(\d+) cols_before=(\d+) cols=(\d+) lines_before=(\d+) lines=(\d+)') { continue }
        $out += [pscustomobject]@{
            Anchor = $anchor
            Rows = [int]$Matches[2]; Cols = [int]$Matches[4]
            ScrollBefore = [int]$Matches[5] - [int]$Matches[1]
            Scroll = [int]$Matches[6] - [int]$Matches[2]
        }
    }
    return $out
}

function Get-NutshellResizeSends {
    <# The debug log's resize.send lines as objects (Cols, Rows). #>
    param([Parameter(Mandatory)] $Session)
    $out = @()
    foreach ($l in ((Get-NutshellDebugLogText -Session $Session) -split "`n")) {
        if ($l -match ' resize\.send cols=(\d+) rows=(\d+)') {
            $out += [pscustomobject]@{ Cols = [int]$Matches[1]; Rows = [int]$Matches[2] }
        }
    }
    return $out
}

Invoke-Case "local_resize_keeps_history" @{ debug_enabled = $true; debug_level_term = "debug"; debug_level_shell = "debug"; debug_log_dir = "debuglogs" } {
    param($s)
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellCmdPrompt -Session $s

    # A fixed starting size (clamped to the work area), then the output.
    $wa = Get-NutshellWorkArea
    $w0 = [int]($wa.Width * 0.9); $h0 = [int]($wa.Height * 0.9)
    $r0 = Set-NutshellWindowSize -Session $s -Width $w0 -Height $h0
    Start-Sleep -Milliseconds 800
    Send-NutshellLine -Session $s -Line 'for /L %i in (1,1,120) do @echo %i'
    Assert-True (Wait-NutshellLog -Session $s -Pattern "(?m)^120\s*$" -TimeoutSec 20) "the 120 numbered lines never finished printing"
    # The caret keeps the typed command line from holding the literal marker.
    Send-NutshellLine -Session $s -Line 'echo KEEP_^MARKER'
    Assert-True (Wait-NutshellLog -Session $s -Pattern "(?m)^KEEP_MARKER\s*$" -TimeoutSec 15) "KEEP_MARKER never reached the log"
    Start-Sleep -Milliseconds 800

    $base = @(Get-NutshellResizeEvents -Session $s).Count
    $baseSend = @(Get-NutshellResizeSends -Session $s).Count

    # Five quick steps down, back to back (-SettleMs 0: no sleep between them).
    # One size goes out per 100 ms, the first at once and the last when its turn
    # comes: how many that makes depends on how long the steps took (55 to 135 ms
    # on the maintainer's PC). 85 leaves room for the 16 ms tick of the app's clock.
    $prevW = $r0.ClientWidth
    $burst = [Diagnostics.Stopwatch]::StartNew()
    for ($i = 1; $i -le 5; $i++) {
        $f = 0.9 - 0.08 * $i
        $r = Set-NutshellWindowSize -Session $s -Width ([int]($wa.Width * $f)) -Height ([int]($wa.Height * $f)) -SettleMs 0
        Assert-True ($r.ClientWidth -lt $prevW) "shrink step ${i} did not shrink the window: client $prevW -> $($r.ClientWidth)"
        $prevW = $r.ClientWidth
    }
    $maxSends = 2 + [int][Math]::Floor($burst.ElapsedMilliseconds / 85)
    Start-Sleep -Milliseconds 1500
    $ev = @(Get-NutshellResizeEvents -Session $s)
    $shrink = @($ev | Select-Object -Skip $base)
    Assert-True (@($shrink | Where-Object { $_.Anchor -ne "top" }).Count -eq 0) "a local shell resize was not anchor=top"
    $sends = @(Get-NutshellResizeSends -Session $s)
    $shrinkSends = @($sends | Select-Object -Skip $baseSend)
    Assert-True ($shrinkSends.Count -ge 1 -and $shrinkSends.Count -le $maxSends) `
        "the shrink burst sent $($shrinkSends.Count) sizes to the ConPTY, expected at most $maxSends (throttle)"
    Assert-True ($shrink.Count -eq $shrinkSends.Count) `
        "the terminal took $($shrink.Count) sizes in the shrink, the ConPTY $($shrinkSends.Count): they must change together"
    $last = $shrink[$shrink.Count - 1]; $lastSend = $shrinkSends[$shrinkSends.Count - 1]
    Assert-True ($lastSend.Rows -eq $last.Rows -and $lastSend.Cols -eq $last.Cols) `
        "the last resize.send $($lastSend.Cols)x$($lastSend.Rows) is not the final grid $($last.Cols)x$($last.Rows)"
    foreach ($e in $shrink) {
        Assert-True ($e.Scroll -ge $e.ScrollBefore) "a shrink lowered the scrollback depth: $($e.ScrollBefore) -> $($e.Scroll)"
    }
    Assert-True ($last.Scroll -gt $shrink[0].ScrollBefore) `
        "the shrink did not push any row into the scrollback: $($shrink[0].ScrollBefore) -> $($last.Scroll)"

    # And five quick steps back up.
    $base = $ev.Count
    $baseSend = $sends.Count
    $burst.Restart()
    for ($i = 4; $i -ge 0; $i--) {
        $f = 0.9 - 0.08 * $i
        $r = Set-NutshellWindowSize -Session $s -Width ([int]($wa.Width * $f)) -Height ([int]($wa.Height * $f)) -SettleMs 0
        Assert-True ($r.ClientWidth -gt $prevW) "grow step did not grow the window: client $prevW -> $($r.ClientWidth)"
        $prevW = $r.ClientWidth
    }
    $maxSends = 2 + [int][Math]::Floor($burst.ElapsedMilliseconds / 85)
    Start-Sleep -Milliseconds 1500
    $grow = @(@(Get-NutshellResizeEvents -Session $s) | Select-Object -Skip $base)
    Assert-True (@($grow | Where-Object { $_.Anchor -ne "top" }).Count -eq 0) "a local shell grow was not anchor=top"
    foreach ($e in $grow) {
        Assert-True ($e.Scroll -ge $e.ScrollBefore) "a grow lowered the scrollback depth: $($e.ScrollBefore) -> $($e.Scroll)"
    }
    $growSends = @(@(Get-NutshellResizeSends -Session $s) | Select-Object -Skip $baseSend)
    Assert-True ($growSends.Count -ge 1 -and $growSends.Count -le $maxSends) `
        "the grow burst sent $($growSends.Count) sizes to the ConPTY, expected at most $maxSends (throttle)"
    Assert-True ($grow.Count -eq $growSends.Count) `
        "the terminal took $($grow.Count) sizes in the grow, the ConPTY $($growSends.Count): they must change together"
    $lastGrow = $grow[$grow.Count - 1]; $lastGrowSend = $growSends[$growSends.Count - 1]
    Assert-True ($lastGrowSend.Rows -eq $lastGrow.Rows -and $lastGrowSend.Cols -eq $lastGrow.Cols) `
        "the last grow resize.send $($lastGrowSend.Cols)x$($lastGrowSend.Rows) is not the final grid $($lastGrow.Cols)x$($lastGrow.Rows)"

    # Select All covers the scrollback: every number once, then the marker and the prompt.
    Set-Clipboard -Value "nutshell-no-selection"
    Send-NutshellCommand -Session $s -Id 2012 -SettleMs 500
    Send-NutshellCommand -Session $s -Id 2010 -SettleMs 500
    $text = Get-Clipboard -Raw
    if ($null -eq $text) { $text = "" }
    $lines = @(([string]$text -split "\r?\n") | ForEach-Object { $_.TrimEnd() } | Where-Object { $_ -ne "" })
    $nums = @($lines | Where-Object { $_ -match '^\d+$' } | ForEach-Object { [int]$_ })
    Assert-True ($nums.Count -eq 120) "the copied screen holds $($nums.Count) numbered lines, expected 120 (each once)"
    for ($i = 0; $i -lt 120; $i++) {
        Assert-True ($nums[$i] -eq $i + 1) "numbered line $($i + 1) is '$($nums[$i])' in the copy -- a line was lost, doubled or reordered"
    }
    Assert-True ($lines.Count -ge 2 -and $lines[$lines.Count - 2] -eq "KEEP_MARKER") "KEEP_MARKER is not the second-to-last line of the copy"
    Assert-True ($lines[$lines.Count - 1] -match '[A-Za-z]:\\[^\r\n]*>$') "the prompt is not the last line of the copy: '$($lines[$lines.Count - 1])'"

    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_resize_keeps_history.png") | Out-Null
    "5 shrinks and 5 grows: anchor=top why=size, at most 2 ConPTY sizes per burst, last = final grid, scrollback never shrank, all 120 lines once then KEEP_MARKER and the prompt"
} -ExtraArgs @("-sn", "cmd") -ExtraProfiles @(@{ name = "cmd"; kind = "local"; shell = "cmd.exe" })

# ---- A session log that cannot be written ---------------------------------------
# Another handle locks every byte of the log, so the app's next write fails on
# the real file system, with no disk filled. The notice comes once for that
# log, and again for a newly started one.
Invoke-Case "log_write_failure_notice" @{} {
    param($s)

    function Lock-LogAndWrite {
        param([string] $Path, [string] $Marker)
        $fs = [IO.File]::Open($Path, 'Open', 'ReadWrite', 'ReadWrite')
        $fs.Lock(0, [long]::MaxValue)
        Send-NutshellLine -Session $s -Line "echo ${Marker}_1"
        Start-Sleep -Milliseconds 500
        Send-NutshellLine -Session $s -Line "echo ${Marker}_2"
        return $fs
    }

    Start-Sleep -Seconds 2
    $log1 = Start-NutshellLogging -Session $s
    Send-NutshellLine -Session $s -Line "echo BEFORE_LOCK"
    Assert-True (Wait-NutshellLog -Session $s -Pattern "BEFORE_LOCK" -TimeoutSec 15) "the log never received output"

    $fs = Lock-LogAndWrite -Path $log1 -Marker "LOST"
    try {
        # Longer than the notice's wait for a pause in typing.
        $dlg = Wait-NutshellDialog -Session $s -Title "^Session Log$" -TimeoutSec 30
        Assert-True ($dlg -ne [IntPtr]::Zero) "no Session Log notice although the log cannot be written"
        Save-NutshellScreenshot -Session $s -Hwnd ([long]$dlg) -Path (Join-Path $Artifacts "log-write-failure-notice.png") | Out-Null
        [NutshellNative]::PostMessage($dlg, $WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 700
        Send-NutshellLine -Session $s -Line "echo LOST_AGAIN"
        $again = Wait-NutshellDialog -Session $s -Title "^Session Log$" -TimeoutSec 5
        Assert-True ($again -eq [IntPtr]::Zero) "the notice came a second time for the same log"
    } finally { $fs.Dispose() }

    Send-NutshellCommand -Session $s -Id 2005 -SettleMs 1500   # IDM_FILE_LOG_STOP
    $log2 = Start-NutshellLogging -Session $s
    $fs = Lock-LogAndWrite -Path $log2 -Marker "NEWLOG"
    try {
        $dlg = Wait-NutshellDialog -Session $s -Title "^Session Log$" -TimeoutSec 30
        Assert-True ($dlg -ne [IntPtr]::Zero) "no notice for a newly started log"
        [NutshellNative]::PostMessage($dlg, $WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    } finally { $fs.Dispose() }
    "one notice per log, again for the next one"
} -ExtraArgs @("-sn", "lc") -ExtraProfiles @(@{ name = "lc"; kind = "local"; shell = "cmd.exe" })

