# 85-telnet.ps1 -- telnet sessions against a scripted loopback responder.
# Dot-sourced by Run-Integration.ps1; depends on its Invoke-Case/Assert-True,
# $ActiveTiers/$Only/$HostName/$User and on NutshellIT.psm1's helpers.
#
# No real device is involved. Each case starts a System.Net.Sockets.TcpListener
# on 127.0.0.1:0 in its own runspace (Start-TelnetResponder), points an extra
# saved profile of kind "telnet" at that port, and connects by name. The
# responder plays a script of steps and records every byte the app sends, so a
# case can check both what reached the terminal and what went out on the wire.
#
# Where a case reads what: the telnet status lines ("Connected to ...",
# "Connection refused by ...") and SSH's "Password entry cancelled." are written
# to the terminal only, never to the session log, so they are read back from the
# terminal with Edit > Select All and the clipboard (Get-TelnetTerminalText).
# Device output and local echo do reach the session log once logging is on.
#
# PowerShell 5.1: no ??, no ternary, no &&. Bytes are [byte[]], text on the wire
# is Latin-1 (code page 28591) so one char is one byte.

$script:IDM_EDIT_SELECT_ALL_TN = 2012
$script:PW_ID_EDIT_TN          = 101
$script:TelnetCurrent          = $null

function ConvertTo-TelnetBytes {
    <# A string as Latin-1 bytes (\r, \n and friends already expanded by the caller). #>
    param([Parameter(Mandatory)] [string] $Text)
    return ,([byte[]][Text.Encoding]::GetEncoding(28591).GetBytes($Text))
}

function Test-TelnetBytesContain {
    <# $true when the byte sequence -Pattern occurs anywhere in -Bytes. #>
    param([byte[]] $Bytes, [Parameter(Mandatory)] [byte[]] $Pattern)
    if ($null -eq $Bytes -or $Bytes.Length -eq 0) { return $false }
    $enc = [Text.Encoding]::GetEncoding(28591)
    $hay = $enc.GetString($Bytes)
    $needle = $enc.GetString($Pattern)
    return ($hay.IndexOf($needle, [StringComparison]::Ordinal) -ge 0)
}

function Start-TelnetResponder {
    <# Listen on 127.0.0.1:<free port>, accept one client and play -Steps:
         @{ DelayMs = n }                         sleep
         @{ Send = [byte[]] }                     write to the client
         @{ Expect = '<regex>'; TimeoutMs = n }   wait until the bytes received
             since the previous Expect, read as Latin-1, match the regex; a miss
             or a hang-up records the failure in State.Failure and stops.
         @{ Drop = $true }                        hang up and wait for the next client
       After the last step it keeps recording until Stop-TelnetResponder.
       Returns @{ Port; Handle; PS; Listener; State }. #>
    param([Parameter(Mandatory)] [hashtable[]] $Steps)

    $listener = [System.Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $listener.Start()
    $port = ([Net.IPEndPoint]$listener.LocalEndpoint).Port

    $state = [hashtable]::Synchronized(@{
        Abort    = $false
        Failure  = ""
        Received = (New-Object System.IO.MemoryStream)
    })

    $work = {
        param($Listener, $PlayList, $State)
        $latin1 = [Text.Encoding]::GetEncoding(28591)
        $client = $null
        try {
            # The next client, or $null (with State.Failure set) when none came.
            $accept = {
                $acceptBy = [DateTime]::UtcNow.AddSeconds(60)
                while (-not $Listener.Pending()) {
                    if ($State.Abort) { return $null }
                    if ([DateTime]::UtcNow -gt $acceptBy) { $State.Failure = "no client connected within 60 s"; return $null }
                    Start-Sleep -Milliseconds 50
                }
                return $Listener.AcceptTcpClient()
            }
            $client = & $accept
            if ($null -eq $client) { return }
            $stream = $client.GetStream()
            $buf = New-Object byte[] 4096
            $mark = 0       # offset into Received where the next Expect starts

            # Pull whatever is waiting into Received. Returns $false once the peer has closed.
            $pump = {
                $alive = $true
                while ($stream.DataAvailable) {
                    $n = $stream.Read($buf, 0, $buf.Length)
                    if ($n -le 0) { $alive = $false; break }
                    [void]$State.Received.Write($buf, 0, $n)
                }
                if ($alive -and $client.Client.Poll(0, [Net.Sockets.SelectMode]::SelectRead) -and $client.Client.Available -eq 0) {
                    $alive = $false
                }
                return $alive
            }

            foreach ($step in $PlayList) {
                if ($State.Abort) { return }
                if ($step.ContainsKey('DelayMs')) {
                    Start-Sleep -Milliseconds ([int]$step.DelayMs)
                    continue
                }
                if ($step.ContainsKey('Drop')) {
                    $client.Close()
                    $client = & $accept
                    if ($null -eq $client) { return }
                    $stream = $client.GetStream()
                    continue
                }
                if ($step.ContainsKey('Send')) {
                    $data = [byte[]]$step.Send
                    $stream.Write($data, 0, $data.Length)
                    $stream.Flush()
                    continue
                }
                if ($step.ContainsKey('Expect')) {
                    $timeoutMs = 10000
                    if ($step.ContainsKey('TimeoutMs')) { $timeoutMs = [int]$step.TimeoutMs }
                    $until = [DateTime]::UtcNow.AddMilliseconds($timeoutMs)
                    $matched = $false
                    while ($true) {
                        $alive = & $pump
                        $all = $State.Received.ToArray()
                        $text = $latin1.GetString($all, $mark, $all.Length - $mark)
                        $m = [regex]::Match($text, [string]$step.Expect)
                        if ($m.Success) { $mark = $mark + $m.Index + $m.Length; $matched = $true; break }
                        if (-not $alive) {
                            $State.Failure = "peer closed while waiting for /" + $step.Expect + "/; got: " + ($text -replace "[^\x20-\x7E]", ".")
                            return
                        }
                        if ($State.Abort) { return }
                        if ([DateTime]::UtcNow -gt $until) {
                            $State.Failure = "timed out waiting for /" + $step.Expect + "/; got: " + ($text -replace "[^\x20-\x7E]", ".")
                            return
                        }
                        Start-Sleep -Milliseconds 20
                    }
                }
            }
            # Script done: keep recording so a case can see what else the app sends.
            while (-not $State.Abort) {
                [void](& $pump)
                Start-Sleep -Milliseconds 50
            }
        } catch {
            $State.Failure = "responder error: " + $_.Exception.Message
        } finally {
            if ($client) { try { $client.Close() } catch { } }
        }
    }

    $ps = [powershell]::Create()
    [void]$ps.AddScript($work)
    [void]$ps.AddArgument($listener)
    [void]$ps.AddArgument($Steps)
    [void]$ps.AddArgument($state)
    $handle = $ps.BeginInvoke()

    return @{ Port = $port; Handle = $handle; PS = $ps; Listener = $listener; State = $state; Stopped = $false; Bytes = [byte[]]@() }
}

function Stop-TelnetResponder {
    <# Stop the responder and return every byte it received. Safe to call twice.
       The recorded failure, if any, is left in $Responder.State.Failure. #>
    param([Parameter(Mandatory)] $Responder)
    if ($Responder.Stopped) { return ,$Responder.Bytes }
    Start-Sleep -Milliseconds 300          # let late bytes arrive before the recorder stops
    $Responder.State.Abort = $true
    [void]$Responder.Handle.AsyncWaitHandle.WaitOne(5000)
    try { [void]$Responder.PS.EndInvoke($Responder.Handle) } catch { }
    try { $Responder.PS.Dispose() } catch { }
    try { $Responder.Listener.Stop() } catch { }
    $Responder.Bytes = [byte[]]($Responder.State.Received.ToArray())
    $Responder.Stopped = $true
    return ,$Responder.Bytes
}

function Assert-TelnetResponderOk {
    <# Fail the case if the script's Expect steps did not all see their bytes. #>
    param([Parameter(Mandatory)] $Responder)
    Assert-True ([string]::IsNullOrEmpty($Responder.State.Failure)) ("the scripted device saw something unexpected: " + $Responder.State.Failure)
}

function Get-TelnetTerminalText {
    <# The terminal's text: Edit > Select All copies it to the clipboard. #>
    param([Parameter(Mandatory)] $Session)
    Set-Clipboard -Value "nutshell-no-selection"
    Send-NutshellCommand -Session $Session -Id $script:IDM_EDIT_SELECT_ALL_TN -SettleMs 500
    $t = Get-Clipboard -Raw
    if ($null -eq $t) { return "" }
    return [string]$t
}

function Wait-TelnetTerminalText {
    <# Wait until the terminal text matches -Pattern (regex); returns $true/$false. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $Pattern, [int] $TimeoutSec = 10)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ((Get-TelnetTerminalText -Session $Session) -match $Pattern) { return $true }
        Start-Sleep -Milliseconds 300
    }
    return $false
}

function Test-TelnetErrorBoxOpen {
    <# $true when a top-level "Connection Error" window of the app exists. #>
    param([Parameter(Mandatory)] $Session)
    foreach ($w in (Get-NutshellWindows -Session $Session)) {
        if (($w -split "`t")[2] -match "Connection Error") { return $true }
    }
    return $false
}

function Invoke-TelnetCase {
    <# Start a responder (unless -Steps is $null, which hands the case a port
       nothing listens on), build a telnet profile "tn" on it, and run the case
       through Invoke-Case connecting by name. The body finds the responder in
       $script:TelnetCurrent and the port in $script:TelnetPort. #>
    param([Parameter(Mandatory)] [string] $Name, [hashtable] $Settings = @{},
          [hashtable[]] $Steps = $null, [hashtable] $Credentials = @{},
          [Parameter(Mandatory)] [scriptblock] $Body)
    if ($ActiveTiers -notcontains "gate") { return }
    if ($Only.Count -gt 0 -and $Only -notcontains $Name) { return }

    $responder = $null
    if ($null -ne $Steps) {
        $responder = Start-TelnetResponder -Steps $Steps
        $port = $responder.Port
    } else {
        # A port that was open a moment ago and is closed now: connect is refused.
        $l = [System.Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
        $l.Start()
        $port = ([Net.IPEndPoint]$l.LocalEndpoint).Port
        $l.Stop()
    }
    $script:TelnetCurrent = $responder
    $script:TelnetPort = $port

    $profile = @{ name = "tn"; kind = "telnet"; host = "127.0.0.1"; port = $port }
    foreach ($k in $Credentials.Keys) { $profile[$k] = $Credentials[$k] }
    try {
        Invoke-Case $Name $Settings $Body -ExtraArgs @("-sn", "tn") -ExtraProfiles @($profile)
    } finally {
        if ($null -ne $responder) { [void](Stop-TelnetResponder -Responder $responder) }
        $script:TelnetCurrent = $null
    }
}

$script:TelnetDebugSettings = @{
    debug_enabled = $true; debug_level_ssh = "debug"; debug_level_term = "trace"
    debug_include_content = $true; debug_log_dir = "debuglogs"
}

# ---- telnet_autologin_never_logs_password -------------------------------------
# Options negotiation, auto-login at "Username:" and "Password:", and the
# password staying out of every log.
$tnIac = [byte[]](0xFF,0xFB,0x01, 0xFF,0xFB,0x03, 0xFF,0xFD,0x1F, 0xFF,0xFD,0x18)   # WILL ECHO, WILL SGA, DO NAWS, DO TTYPE
$tnSteps1 = @(
    @{ DelayMs = 1500 },
    @{ Send = [byte[]]($tnIac + (ConvertTo-TelnetBytes "`r`nUsername: ")) },
    @{ Expect = 'ituser\r\n'; TimeoutMs = 15000 },
    @{ Send = (ConvertTo-TelnetBytes "ituser`r`n") },
    @{ Send = (ConvertTo-TelnetBytes "Password: ") },
    @{ Expect = 'itpass9\r\n'; TimeoutMs = 15000 },
    @{ Send = (ConvertTo-TelnetBytes "`r`nRouter>") }
)
Invoke-TelnetCase -Name "telnet_autologin_never_logs_password" -Settings $script:TelnetDebugSettings `
    -Steps $tnSteps1 -Credentials @{ username = "ituser"; password = "itpass9" } -Body {
    param($s)
    $r = $script:TelnetCurrent
    $port = $script:TelnetPort

    Start-NutshellLogging -Session $s | Out-Null
    Assert-True (Wait-NutshellLog -Session $s -Pattern 'Router>' -TimeoutSec 25) `
        "the device's 'Router>' prompt never reached the session log -- the auto-login did not complete"

    $got = Stop-TelnetResponder -Responder $r
    Assert-TelnetResponderOk -Responder $r
    Assert-True (Test-TelnetBytesContain $got ([byte[]](0xFF,0xFB,0x1F,0xFF,0xFA,0x1F))) `
        "the app did not answer DO NAWS with WILL NAWS followed by the window-size subnegotiation"
    Assert-True (Test-TelnetBytesContain $got ([byte[]](0xFF,0xFB,0x18))) `
        "the app did not answer DO TERMINAL-TYPE with WILL TERMINAL-TYPE"

    # The status line goes to the terminal only (not the session log).
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern ("Connected to 127\.0\.0\.1:" + $port + " \(telnet") -TimeoutSec 5) `
        "the tab never showed 'Connected to 127.0.0.1:$port (telnet ...'"

    $log = Get-NutshellLogText -Session $s
    Assert-True ($log -match [regex]::Escape("Router>")) "the session log lacks the device prompt"
    Assert-True ($log -notmatch 'itpass9') "the session log contains the telnet password"

    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'telnet\.connect\.done' -TimeoutSec 5) `
        "the debug log has no telnet.connect.done event (debug logging did not run, so the next check would be vacuous)"
    # telnet.connect.target is logged only when content logging is on, so its
    # presence proves the content-gated events ran and the absence check means something.
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'telnet\.connect\.target' -TimeoutSec 5) `
        "the debug log has no telnet.connect.target event (content logging did not run, so the next check would be vacuous)"
    Assert-True ((Get-NutshellDebugLogText -Session $s) -notmatch 'itpass9') "the debug log contains the telnet password"
    "negotiated NAWS and TTYPE, logged in at Username:/Password:, reached Router>; the password is in neither the session log nor the debug log"
}

# ---- telnet_port_refused_reports_in_tab ---------------------------------------
Invoke-TelnetCase -Name "telnet_port_refused_reports_in_tab" -Settings $script:TelnetDebugSettings -Body {
    param($s)
    $port = $script:TelnetPort
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern ("Connection refused by 127\.0\.0\.1:" + $port) -TimeoutSec 15) `
        "the tab never showed 'Connection refused by 127.0.0.1:$port'"
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'telnet\.connect\.fail .*outcome=refused' -TimeoutSec 5) `
        "the debug log has no telnet.connect.fail outcome=refused event"
    Start-Sleep -Milliseconds 1000
    Assert-True (-not (Test-TelnetErrorBoxOpen -Session $s)) `
        "a 'Connection Error' dialog opened; a telnet connect failure is reported in the tab only"
    "a refused telnet connect printed 'Connection refused by 127.0.0.1:$port' in the tab, logged outcome=refused, and opened no dialog"
}

# ---- telnet_port_check_is_passive_and_echoes_locally ---------------------------
# No username and no password: a port check. Nothing is sent but what is typed,
# no option negotiation goes out, and the typing is echoed locally.
$tnSteps3 = @(
    @{ DelayMs = 1500 },
    @{ Send = (ConvertTo-TelnetBytes "220 ready`r`n") },
    @{ Expect = 'HELO it\r\n'; TimeoutMs = 20000 }
)
Invoke-TelnetCase -Name "telnet_port_check_is_passive_and_echoes_locally" -Steps $tnSteps3 -Body {
    param($s)
    $r = $script:TelnetCurrent
    Start-NutshellLogging -Session $s | Out-Null
    Assert-True (Wait-NutshellLog -Session $s -Pattern '220 ready' -TimeoutSec 15) `
        "the device's banner never reached the session log"
    Send-NutshellLine -Session $s -Line "HELO it"
    Assert-True (Wait-NutshellLog -Session $s -Pattern 'HELO it' -TimeoutSec 10) `
        "the typed line was not echoed locally into the session log"
    Start-Sleep -Milliseconds 500
    $got = Stop-TelnetResponder -Responder $r
    Assert-TelnetResponderOk -Responder $r
    Assert-True (-not (Test-TelnetBytesContain $got ([byte[]](0xFF)))) `
        "the app sent an IAC byte (0xFF) on a plain port check: it must not negotiate options unasked"
    "a credential-less profile sent only 'HELO it' CRLF (no 0xFF bytes) and echoed it locally"
}

# ---- telnet_password_box_asks_and_sends ---------------------------------------
# A username and no saved password: the box opens at the device's password
# prompt; the typed password is sent, and neither logged nor saved (tick off).
$tnSteps4 = @(
    @{ DelayMs = 1500 },
    @{ Send = (ConvertTo-TelnetBytes "login: ") },
    @{ Expect = 'ituser\r\n'; TimeoutMs = 15000 },
    @{ Send = (ConvertTo-TelnetBytes "ituser`r`nPassword: ") },
    @{ Expect = 'boxpass1\r\n'; TimeoutMs = 40000 },
    @{ Send = (ConvertTo-TelnetBytes "`r`n`$ ") }
)
Invoke-TelnetCase -Name "telnet_password_box_asks_and_sends" -Steps $tnSteps4 -Credentials @{ username = "ituser" } -Body {
    param($s)
    $r = $script:TelnetCurrent
    Start-NutshellLogging -Session $s | Out-Null

    $dlg = Wait-NutshellDialog -Session $s -Title '^Password$' -TimeoutSec 25
    Assert-True ($dlg -ne [IntPtr]::Zero) "no 'Password' box appeared at the device's password prompt"
    $edit = Get-NutshellControl -Dialog $dlg -Id $script:PW_ID_EDIT_TN
    Assert-True ($edit -ne [IntPtr]::Zero) "the Password box has no edit field (id $($script:PW_ID_EDIT_TN))"
    Set-NutshellControlText -Control $edit -Text "boxpass1"
    $ok = Get-NutshellControl -Dialog $dlg -Id 1       # IDOK
    Assert-True ($ok -ne [IntPtr]::Zero) "the Password box has no OK button"
    Invoke-NutshellButton -Control $ok

    Assert-True (Wait-NutshellLog -Session $s -Pattern '\$ ' -TimeoutSec 20) `
        "the device's shell prompt never arrived after the password was entered"
    $got = Stop-TelnetResponder -Responder $r
    Assert-TelnetResponderOk -Responder $r

    Start-Sleep -Milliseconds 1000
    Assert-True ((Get-NutshellLogText -Session $s) -notmatch 'boxpass1') "the session log contains the typed password"
    $cfgPath = Join-Path $s.Env.Root "nutshell.config"
    # config_save writes secrets DPAPI-encrypted, so plaintext never appears; assert
    # on the tn profile's stored password field instead: it must still be empty.
    $cfgJson = [IO.File]::ReadAllText($cfgPath) | ConvertFrom-Json
    $tnProf = @($cfgJson.profiles | Where-Object { $_.name -eq "tn" })
    Assert-True ($tnProf.Count -eq 1) "nutshell.config has no single 'tn' profile to check"
    Assert-True ([string]$tnProf[0].password -eq "") "the tn profile gained a stored password although 'Save password to this profile' was not ticked"
    "the Password box opened at the prompt, its text reached the device, and the password is in neither the session log nor nutshell.config"
}

# ---- telnet_reconnect_after_full_screen_program --------------------------------
# The link drops while a full-screen program has the terminal: alternate screen,
# scroll region, hidden cursor, bracketed paste, application cursor keys, reverse
# video. The program's last screen stays up until the tab reconnects; then the tab
# is an ordinary one again, with the scrollback from before the drop.
$tnEsc = [string][char]27
$tnOld = (1..60 | ForEach-Object { "OLD{0:D3}`r`n" -f $_ }) -join ""
$tnNew = (1..100 | ForEach-Object { "NEW{0:D3}`r`n" -f $_ }) -join ""
$tnVim = $tnEsc + "[?1049h" + $tnEsc + "[?1h" + $tnEsc + "[?2004h" + $tnEsc + "[1;5r" +
         ((1..8 | ForEach-Object { $tnEsc + "[" + $_ + ";1HPAGE" + $_ + " of the file" }) -join "") +
         $tnEsc + "[?25l" + $tnEsc + "[3;1H" + $tnEsc + "[7m"
$tnSteps5 = @(
    @{ DelayMs = 1500 },
    @{ Send = (ConvertTo-TelnetBytes ($tnOld + "router# vim")) },
    @{ Send = (ConvertTo-TelnetBytes $tnVim) },
    @{ DelayMs = 1500 },
    @{ Drop = $true },
    @{ DelayMs = 1000 },
    @{ Send = (ConvertTo-TelnetBytes ($tnNew + "router# ")) },
    @{ Expect = '\x1b\[A'; TimeoutMs = 30000 }     # Up as a shell gets it, not ESC O A
)
Invoke-TelnetCase -Name "telnet_reconnect_after_full_screen_program" -Settings $script:TelnetDebugSettings -Steps $tnSteps5 -Body {
    param($s)
    $r = $script:TelnetCurrent
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'term\.alt_screen\.enter' -TimeoutSec 15) `
        "the scripted program never reached the alternate screen"
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'Connection closed by 127\.0\.0\.1' -TimeoutSec 15) `
        "the tab never reported the drop"
    $dead = Get-TelnetTerminalText -Session $s
    $pages = [regex]::Matches($dead, 'PAGE\d of the file').Count
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "telnet_reconnect-1-dropped.png") | Out-Null

    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 1000      # a disconnected tab: reconnect
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern 'term\.begin_connection .*was_alt=1' -TimeoutSec 5) `
        "the debug log has no term.begin_connection was_alt=1 event"
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'NEW100' -TimeoutSec 20) `
        "the new connection's output never arrived"
    Start-Sleep -Milliseconds 500
    $text = Get-TelnetTerminalText -Session $s
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "telnet_reconnect-2-live.png") | Out-Null
    $old = [regex]::Matches($text, 'OLD\d{3}').Count
    $new = [regex]::Matches($text, 'NEW\d{3}').Count
    $closed = [regex]::Matches($text, 'Connection closed by').Count
    Assert-True ($old -eq 60) "the scrollback holds $old of the 60 lines from before the drop"
    Assert-True ($new -eq 100) "the scrollback holds $new of the 100 lines from after the reconnect"
    Assert-True ($closed -eq 1) "the line 'Connection closed by' is there $closed times, expected once"
    Assert-True ($text -notmatch 'PAGE\d') "the dead program's screen is still there after the reconnect"
    Assert-True ($pages -eq 8) "after the drop $pages of the program's 8 lines were still on view"

    Send-NutshellKey -Session $s -Key Up -SettleMs 500
    Send-NutshellWheel -Session $s -Lines 90
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "telnet_reconnect-3-scrolled.png") | Out-Null
    $area = @{ X = 0.0; Y = 0.2; W = 0.6; H = 0.7 }
    $live = Get-NutshellRegionHash -Path (Join-Path $Artifacts "telnet_reconnect-2-live.png") -Region $area
    $back = Get-NutshellRegionHash -Path (Join-Path $Artifacts "telnet_reconnect-3-scrolled.png") -Region $area
    Assert-True ($live -ne $back) "the wheel did not scroll the reconnected tab"
    [void](Stop-TelnetResponder -Responder $r)
    Assert-TelnetResponderOk -Responder $r
    "the program's 8 lines stayed after the drop; reconnected: 60 old and 100 new lines in the scrollback, the wheel scrolls, Up sends ESC [ A"
}

# ---- ssh_password_box_cancel_reports_in_tab -----------------------------------
# An SSH password-auth profile with nothing saved asks with the same box;
# Cancel ends the attempt quietly, in the tab, with no dialog. Needs the
# real SSH host the driver was given (it only has to reach the auth stage).
if (($ActiveTiers -contains "gate") -and ($Only.Count -eq 0 -or $Only -contains "ssh_password_box_cancel_reports_in_tab")) {
    $sshProfile = @{
        name = "sp"; kind = "ssh"; host = $HostName; port = 22; username = $User
        auth_type = "password"; password = ""
    }
    Invoke-Case "ssh_password_box_cancel_reports_in_tab" $script:TelnetDebugSettings {
        param($s)
        $dlg = Wait-NutshellDialog -Session $s -Title 'SSH Password' -TimeoutSec 30
        Assert-True ($dlg -ne [IntPtr]::Zero) "no 'SSH Password' box appeared for a password-auth profile with no saved password"
        $cancel = Get-NutshellControl -Dialog $dlg -Id 2     # IDCANCEL
        Assert-True ($cancel -ne [IntPtr]::Zero) "the SSH Password box has no Cancel button"
        Invoke-NutshellButton -Control $cancel
        Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'Password entry cancelled\.' -TimeoutSec 10) `
            "the tab never showed 'Password entry cancelled.'"
        Start-Sleep -Milliseconds 1000
        Assert-True (-not (Test-TelnetErrorBoxOpen -Session $s)) `
            "a 'Connection Error' dialog opened after the user cancelled the password box"
        "Cancel in the SSH Password box printed 'Password entry cancelled.' in the tab and opened no error box"
    } -ExtraArgs @("-sn", "sp") -ExtraProfiles @($sshProfile)
}

# ---- telnet_failed_reconnect_clears_log_key -------------------------------------
# Reconnecting closes the session log. When the new attempt fails, nothing
# opens another, so the tab's [L] key must not stay green. After the failure the
# tab's dot is red, so any success colour left in the strip is the key.
Invoke-TelnetCase -Name "telnet_failed_reconnect_clears_log_key" -Steps @(
        @{ Send = (ConvertTo-TelnetBytes "ready`r`n") }) -Body {
    param($s)
    function Test-StripHasSuccess {
        param([string] $File)
        $path = Join-Path $Artifacts $File
        Save-NutshellScreenshot -Session $s -Path $path | Out-Null
        $band = Get-NutshellTabStripRegion -Session $s -Pad 0.005
        $c = Get-NutshellThemeColor -Name "Onyx Synapse" -Token "success"
        return ($null -ne (Find-NutshellColorInRegion -Path $path -Rgb @($c.R, $c.G, $c.B) -YMin $band.Y -YMax ($band.Y + $band.H)))
    }
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'ready' -TimeoutSec 15) "never connected"
    Start-NutshellLogging -Session $s | Out-Null
    # Hang up and stop listening: the reconnect is refused.
    [void](Stop-TelnetResponder -Responder $script:TelnetCurrent)
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'Connection closed by' -TimeoutSec 15) "the tab never reported the drop"
    Assert-True (Test-StripHasSuccess "telnet_log_key-1-logging.png") "the [L] key is not lit although the tab is logging"
    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 1000
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'refused' -TimeoutSec 20) "the reconnect did not fail"
    Start-Sleep -Milliseconds 500
    Assert-True (-not (Test-StripHasSuccess "telnet_log_key-2-failed.png")) "the [L] key is still lit after a failed reconnect closed the log"
    "[L] off after a failed reconnect"
}

# ---- telnet_reconnect_relights_log_key ------------------------------------------
# The other half: with logging_enabled a reconnect that succeeds opens a new log
# and the key is lit again. The dot and the key share the success colour, so the
# pixels in the strip are counted: with the key unlit only the dot's are left.
Invoke-TelnetCase -Name "telnet_reconnect_relights_log_key" -Settings @{ logging_enabled = $true } -Steps @(
        @{ Send = (ConvertTo-TelnetBytes "ready`r`n") },
        @{ DelayMs = 4000 },
        @{ Drop = $true },
        @{ Send = (ConvertTo-TelnetBytes "again`r`n") }) -Body {
    param($s)
    function Measure-StripSuccess {
        param([string] $File)
        $path = Join-Path $Artifacts $File
        Save-NutshellScreenshot -Session $s -Path $path | Out-Null
        $band = Get-NutshellTabStripRegion -Session $s -Pad 0.005
        $c = Get-NutshellThemeColor -Name "Onyx Synapse" -Token "success"
        $bmp = New-Object System.Drawing.Bitmap $path
        try {
            $n = 0
            for ($y = [int]($bmp.Height * $band.Y); $y -lt [int]($bmp.Height * ($band.Y + $band.H)); $y += 2) {
                for ($x = 0; $x -lt [int]($bmp.Width * 0.4); $x += 2) {
                    $p = $bmp.GetPixel($x, $y)
                    if ([Math]::Abs($p.R - $c.R) -le 20 -and [Math]::Abs($p.G - $c.G) -le 20 -and [Math]::Abs($p.B - $c.B) -le 20) { $n++ }
                }
            }
            return $n
        } finally { $bmp.Dispose() }
    }
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'ready' -TimeoutSec 15) "never connected"
    Start-Sleep -Milliseconds 500
    $before = Measure-StripSuccess "telnet_log_key-3-first.png"
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'Connection closed by' -TimeoutSec 15) "the tab never reported the drop"
    Start-Sleep -Milliseconds 1100      # the new log's name is to the second
    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 1000
    Assert-True (Wait-TelnetTerminalText -Session $s -Pattern 'again' -TimeoutSec 20) "the reconnect did not succeed"
    Start-Sleep -Milliseconds 500
    $after = Measure-StripSuccess "telnet_log_key-4-again.png"
    Assert-True ($before -gt 0 -and $after -ge (0.9 * $before)) "success pixels in the strip: $before when first connected, $after after the reconnect -- the [L] key is not lit again"
    $logs = @(Get-ChildItem -Path $s.Env.Logs -Filter *.log)
    Assert-True ($logs.Count -eq 2) "expected a second session log, found $($logs.Count)"
    "[L] lit again ($before then $after pixels), second log opened"
}

