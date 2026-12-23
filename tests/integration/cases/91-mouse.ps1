# 91-mouse.ps1 -- mouse reporting (docs/superpowers/specs/2026-12-04-mouse-reporting-design.md):
# a program that asks for xterm mouse modes gets the click, in SGR (1006) or the
# default X10-style encoding; Shift keeps the mouse for Nutshell; and on the
# alternate screen with no mouse mode the wheel sends arrow keys.
# Dot-sourced by Run-Integration.ps1 (Invoke-Case/Assert-True are defined there).
# Depends on Start-NutshellCatV/Stop-NutshellCatV/Get-NutshellKeysRegion from
# cases\90-keys.ps1 (name order: 90 loads first), and on the helpers in
# NutshellIT.psm1: Get-NutshellTermGeometry, Get-NutshellCellPoint,
# Send-NutshellDrag, Send-NutshellWheel.
#
# Each of the first three cases sets the modes with printf, then starts the
# `cat -v` harness (see the header of 90-keys.ps1), so the bytes Nutshell sends
# are read back as caret notation: ESC -> "^[". A plain click is
# Send-NutshellDrag with -From equal to -To and -Steps 0: a button-down and a
# button-up sent to the main window, with MK_SHIFT in the down's wParam when
# -Shift is given (the app reads Shift from the message, never GetKeyState, so
# nothing needs the foreground). Cell coordinates are 1-based on the wire:
# cell (row 3, col 4) is x=5, y=4; in the default encoding a coordinate is the
# byte 32+value, so x=5 is '%' and y=4 is '$', and the press button byte
# (32+0) is a space, the release (32+3) '#'.
#
# The modes are switched off again after cat -v ends, so the next case (and the
# shell's own prompt) is not left with mouse reporting on.

$script:MouseSettings = @{ debug_enabled = $true; debug_level_render = "trace"; debug_level_general = "debug"; debug_log_dir = "debuglogs" }

function Start-MouseCase {
    <# Session log on, shell ready, screen cleared, the given private modes set
       by printf, then cat -v started. Returns the grid geometry. #>
    param($s, [string] $Modes)
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellShell -Session $s
    Send-NutshellLine -Session $s -Line "clear" -SettleMs 800
    $g = Get-NutshellTermGeometry -Session $s
    Send-NutshellLine -Session $s -Line "printf '\033[?${Modes}h'" -SettleMs 400
    Start-NutshellCatV -Session $s
    return $g
}

function Stop-MouseCase {
    <# End cat -v, then switch the modes off again. #>
    param($s, [string] $Modes)
    Stop-NutshellCatV -Session $s
    Send-NutshellLine -Session $s -Line "printf '\033[?${Modes}l'" -SettleMs 300
}

# ---- SGR: one press, one release ---------------------------------------------------
Invoke-Case "mouse_click_reports_sgr" $script:MouseSettings {
    param($s)
    $g = Start-MouseCase $s "1000;1006"
    try {
        $pt = Get-NutshellCellPoint -Geo $g -Row 3 -Col 4
        Send-NutshellDrag -Session $s -From $pt -To $pt -Steps 0
        Start-Sleep -Milliseconds 300
    } finally {
        Stop-MouseCase $s "1000;1006"
    }
    $region = Get-NutshellKeysRegion -Session $s
    Assert-True ($null -ne $region) "no captured region between KEYS_BEGIN/KEYS_END"
    $press = [regex]::Matches($region, [regex]::Escape('^[[<0;5;4M')).Count
    $release = [regex]::Matches($region, [regex]::Escape('^[[<0;5;4m')).Count
    Assert-True ($press -eq 1) "expected exactly one SGR press ^[[<0;5;4M, found $press in: $region"
    Assert-True ($release -eq 1) "expected exactly one SGR release ^[[<0;5;4m, found $release in: $region"
    "left click at row 3, col 4 -> one ^[[<0;5;4M and one ^[[<0;5;4m"
}

# ---- Default (X10-style) encoding when 1006 is not set -----------------------------
Invoke-Case "mouse_click_reports_default_encoding" $script:MouseSettings {
    param($s)
    $g = Start-MouseCase $s "1000"
    try {
        $pt = Get-NutshellCellPoint -Geo $g -Row 3 -Col 4
        Send-NutshellDrag -Session $s -From $pt -To $pt -Steps 0
        Start-Sleep -Milliseconds 300
    } finally {
        Stop-MouseCase $s "1000"
    }
    $region = Get-NutshellKeysRegion -Session $s
    Assert-True ($null -ne $region) "no captured region between KEYS_BEGIN/KEYS_END"
    Assert-True ($region -notmatch [regex]::Escape('^[[<')) "an SGR report arrived with only mode 1000 set: $region"
    # ESC [ M, then 32+b, 32+x, 32+y: press ' ' (b=0), release '#' (b=3), x=5 '%', y=4 '$'.
    Assert-True ($region -match ([regex]::Escape('^[[M') + ' %\$')) "no default-encoding press (ESC [ M, space, '%', dollar) in: $region"
    Assert-True ($region -match ([regex]::Escape('^[[M') + '#%\$')) "no default-encoding release (ESC [ M, '#', '%', dollar) in: $region"
    'mode 1000 only: press ESC [ M + space, %, $; release ESC [ M + #, %, $'
}

# ---- Shift keeps the mouse for Nutshell --------------------------------------------
Invoke-Case "mouse_shift_click_not_reported" $script:MouseSettings {
    param($s)
    $g = Start-MouseCase $s "1000;1006"
    try {
        $pt = Get-NutshellCellPoint -Geo $g -Row 3 -Col 4
        Send-NutshellDrag -Session $s -From $pt -To $pt -Steps 0 -Shift
        Start-Sleep -Milliseconds 300
    } finally {
        Stop-MouseCase $s "1000;1006"
    }
    $region = Get-NutshellKeysRegion -Session $s
    Assert-True ($null -ne $region) "no captured region between KEYS_BEGIN/KEYS_END"
    Assert-True ($region -notmatch [regex]::Escape('^[[<')) "a Shift+click was reported to the program: $region"
    Assert-True ($region -notmatch [regex]::Escape('^[[M')) "a Shift+click was reported to the program: $region"
    "Shift+click with modes 1000;1006 set sends nothing to the program"
}

# ---- Alternate screen, no mouse mode: the wheel does nothing unless asked to -----
# alt_screen_wheel is "nothing" by default (a full-screen program that does not
# ask for the mouse gets no keys from the wheel) and "arrows" sends arrow keys.

function Invoke-WheelInLess {
    <# Open less on 200 numbered lines, send one wheel notch down, return the
       highest line number less drew afterwards (0: it drew nothing) and the
       terminal height. With -ProveAlive a Down arrow key follows, which must
       move less: it shows a quiet log means the wheel sent nothing. #>
    param($s, [switch] $ProveAlive)
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellShell -Session $s
    $tmpFile = $null
    $highest = {
        param($from)
        $new = (Get-NutshellLogText -Session $s).Substring($from)
        $nums = @([regex]::Matches($new, "(?m)(\d+)\s*$") | ForEach-Object { [int]$_.Groups[1].Value })
        if ($nums.Count -gt 0) { ($nums | Measure-Object -Maximum).Maximum } else { 0 }
    }
    try {
        Send-NutshellLine -Session $s -Line 'echo NSM_LINES=$(tput lines)' -SettleMs 300
        Assert-True (Wait-NutshellLog -Session $s -Pattern "NSM_LINES=(\d+)" -TimeoutSec 5) "no tput lines report"
        $termLines = [int][regex]::Match((Get-NutshellLogText -Session $s), "NSM_LINES=(\d+)").Groups[1].Value
        Send-NutshellLine -Session $s -Line 'echo NSM_PID=$$' -SettleMs 300
        Assert-True (Wait-NutshellLog -Session $s -Pattern "NSM_PID=(\d+)" -TimeoutSec 5) "no PID captured for temp file naming"
        $shellPid = [regex]::Match((Get-NutshellLogText -Session $s), "NSM_PID=(\d+)").Groups[1].Value
        $tmpFile = "/tmp/nsm_wheel_$shellPid.txt"
        Send-NutshellLine -Session $s -Line "seq 1 200 > $tmpFile" -SettleMs 400
        # LESS= clears an inherited -X, which would keep less off the alternate screen.
        Send-NutshellLine -Session $s -Line "LESS= less $tmpFile" -SettleMs 1200
        Assert-True (Wait-NutshellLog -Session $s -Pattern "(?m)^1\s*$" -TimeoutSec 8) "less never drew its first screen (no line '1' seen in the log)"

        $lenBefore = (Get-NutshellLogText -Session $s).Length
        # One notch down (a negative -Lines is wheel-down).
        Send-NutshellWheel -Session $s -Lines -3
        Start-Sleep -Milliseconds 900
        $max = & $highest $lenBefore
        if ($ProveAlive) {
            $lenKey = (Get-NutshellLogText -Session $s).Length
            Send-NutshellKey -Session $s -Key Down -SettleMs 900
            Assert-True ((& $highest $lenKey) -ge $termLines) "less did not move for a Down arrow key either; the case proves nothing"
        }
        return [pscustomobject]@{ Max = $max; Lines = $termLines }
    } finally {
        Send-NutshellText -Session $s -Text "q" -SettleMs 400
        if ($tmpFile) { Send-NutshellLine -Session $s -Line "rm -f $tmpFile" -SettleMs 300 }
    }
}

$script:WheelArrowSettings = $script:MouseSettings.Clone()
$script:WheelArrowSettings["alt_screen_wheel"] = "arrows"

Invoke-Case "mouse_wheel_scrolls_less" $script:WheelArrowSettings {
    param($s)
    $r = Invoke-WheelInLess $s
    # less shows termLines-1 numbered lines on entry (the last row is its
    # prompt), so a line number of termLines or more can only have been
    # drawn by moving the view down.
    Assert-True ($r.Max -ge $r.Lines) "the wheel did not move less: highest line number drawn afterwards was $($r.Max), expected >= $($r.Lines) (the terminal height)"
    "alt_screen_wheel arrows: a wheel notch down in less moved the view: line $($r.Max) drawn (terminal height $($r.Lines))"
}

Invoke-Case "mouse_wheel_does_nothing_in_less_by_default" $script:MouseSettings {
    param($s)
    $r = Invoke-WheelInLess $s -ProveAlive
    Assert-True ($r.Max -eq 0) "the wheel moved less with the default setting: line $($r.Max) was drawn"
    "default alt_screen_wheel: a wheel notch in less drew nothing; a Down arrow key still moved it"
}
