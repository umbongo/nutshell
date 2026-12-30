# 86-close-in-flight.ps1 -- closing the app or a tab while something is running.
# Dot-sourced by Run-Integration.ps1; uses the scripted loopback responder of
# 85-telnet.ps1 (Start-TelnetResponder), which here also plays the SSH server
# that never answers and the AI provider that stops half way through a reply.
#
# No SSH host, no real device, no AI key and no clipboard. What each case asks:
# the process ends by itself, soon, with exit code 0, and what it was writing is
# whole. tests/test_ai_panel_win.c holds the finer AI panel cases.

function Assert-ClosesByItself {
    <# Post WM_CLOSE to the main window and wait for the process to end with
       exit code 0 within -WithinSec. Returns how long it took, in ms. #>
    param([Parameter(Mandatory)] $Session, [Parameter(Mandatory)] [string] $While, [double] $WithinSec = 5)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    [NutshellNative]::PostMessage($Session.Main, $WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $gone = $Session.Process.WaitForExit([int]($WithinSec * 1000))
    $ms = $clock.ElapsedMilliseconds
    Assert-True $gone "the app was still running ${WithinSec}s after it was closed while $While"
    Assert-True ($Session.Process.ExitCode -eq 0) "closed while ${While}: exit code $($Session.Process.ExitCode), expected 0"
    return $ms
}

function Wait-ResponderBytes {
    <# Wait until the responder has received something; $true/$false. #>
    param([Parameter(Mandatory)] $Responder, [int] $TimeoutSec = 15)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ($Responder.State.Received.Length -gt 0) { return $true }
        Start-Sleep -Milliseconds 100
    }
    return $false
}

function Get-CountedLines {
    <# The numbers of the "row NNNNN end" lines in a session log, after checking
       that they run from the first one seen without a gap, a repeat or a torn
       line (the very last one may be cut short). #>
    param([Parameter(Mandatory)] [string] $Text)
    $rows = @([regex]::Matches($Text, 'row (\d{5}) end') | ForEach-Object { [int]$_.Groups[1].Value })
    Assert-True ($rows.Count -gt 0) "the session log holds none of the device's output"
    for ($i = 1; $i -lt $rows.Count; $i++) {
        Assert-True ($rows[$i] -eq $rows[$i - 1] + 1) "the session log goes from row $($rows[$i - 1]) to row $($rows[$i])"
    }
    return ,$rows
}

# About 20 s of output: 200 rows every 100 ms, far more than a case waits for.
$cifStream = @(@{ DelayMs = 1000 })
for ($i = 0; $i -lt 200; $i++) {
    $cifText = (($i * 200)..($i * 200 + 199) | ForEach-Object { "row {0:D5} end`r`n" -f $_ }) -join ''
    $cifStream += @{ Send = (ConvertTo-TelnetBytes $cifText) }
    $cifStream += @{ DelayMs = 100 }
}

# ---- close_app_while_signing_in ------------------------------------------------
# The server takes the connection and never says a word, so the connection
# thread sits in the SSH handshake when the app is closed.
if (($ActiveTiers -contains "gate") -and ($Only.Count -eq 0 -or $Only -contains "close_app_while_signing_in")) {
    $cifServer = Start-TelnetResponder -Steps @(@{ DelayMs = 1 })
    try {
        Invoke-Case "close_app_while_signing_in" @{} -ExtraArgs @("-sn", "quiet") -ExtraProfiles @(
            @{ name = "quiet"; kind = "ssh"; host = "127.0.0.1"; port = $cifServer.Port; username = "nobody"
               auth_type = "key"; key_path = "no-such-key" }) -Body {
            param($s)
            Assert-True (Wait-ResponderBytes -Responder $cifServer) "the app never greeted the SSH server"
            Start-Sleep -Milliseconds 500
            $ms = Assert-ClosesByItself -Session $s -While "a connection was signing in"
            "closed in the SSH handshake: exit code 0 after $ms ms"
        }
    } finally { [void](Stop-TelnetResponder -Responder $cifServer) }
}

# ---- close_app_while_output_is_logged -------------------------------------------
Invoke-TelnetCase -Name "close_app_while_output_is_logged" -Settings @{ logging_enabled = $true } -Steps $cifStream -Body {
    param($s)
    $s.Log = $null
    $deadline = (Get-Date).AddSeconds(15)
    while ((Get-Date) -lt $deadline -and -not $s.Log) {
        $f = Get-ChildItem -Path $s.Env.Logs -Filter *.log | Select-Object -First 1
        if ($f) { $s.Log = $f.FullName } else { Start-Sleep -Milliseconds 100 }
    }
    Assert-True (Wait-NutshellLog -Session $s -Pattern 'row 01000 end' -TimeoutSec 20) "the output never reached the session log"
    $ms = Assert-ClosesByItself -Session $s -While "output was being logged"
    $rows = Get-CountedLines -Text (Get-NutshellLogText -Session $s)
    Assert-True ($rows[-1] -lt 39999) "the device had finished before the app was closed; the case proves nothing"
    "closed in mid output: exit code 0 after $ms ms, rows $($rows[0]) to $($rows[-1]) in the log without a gap"
}

# ---- close_tab_while_output_is_logged -------------------------------------------
# The only tab goes; the app stays, lets go of the log and still closes.
Invoke-TelnetCase -Name "close_tab_while_output_is_logged" -Settings @{ logging_enabled = $true } -Steps $cifStream -Body {
    param($s)
    $deadline = (Get-Date).AddSeconds(15)
    while ((Get-Date) -lt $deadline -and -not $s.Log) {
        $f = Get-ChildItem -Path $s.Env.Logs -Filter *.log | Select-Object -First 1
        if ($f) { $s.Log = $f.FullName } else { Start-Sleep -Milliseconds 100 }
    }
    Assert-True (Wait-NutshellLog -Session $s -Pattern 'row 01000 end' -TimeoutSec 20) "the output never reached the session log"
    Close-NutshellTab -Session $s -Index 0
    # Opening it for ourselves alone works only once the app has closed it.
    $free = $false
    $deadline = (Get-Date).AddSeconds(5)
    while ((Get-Date) -lt $deadline -and -not $free) {
        try { [IO.File]::Open($s.Log, 'Open', 'ReadWrite', 'None').Dispose(); $free = $true } catch { Start-Sleep -Milliseconds 100 }
    }
    Assert-True $free "the session log was still open 5 s after its tab was closed"
    Assert-True (-not $s.Process.HasExited) "the app went with its last tab"
    $rows = Get-CountedLines -Text (Get-NutshellLogText -Session $s)
    $size = (Get-Item $s.Log).Length
    Start-Sleep -Milliseconds 700
    Assert-True ((Get-Item $s.Log).Length -eq $size) "the log of the closed tab still grows"
    $ms = Assert-ClosesByItself -Session $s -While "no tab was left"
    "tab closed in mid output: log let go of at row $($rows[-1]), no gap; the app then ended with exit code 0 after $ms ms"
}

# ---- close_app_with_settings_open -----------------------------------------------
# The taskbar can close the main window under an open dialog. Nobody pressed
# Save, so the config is not written at all.
Invoke-TelnetCase -Name "close_app_with_settings_open" -Steps $cifStream -Body {
    param($s)
    $config = Join-Path $s.Env.Root "nutshell.config"
    [void](Open-NutshellSettings -Session $s)
    $before = [IO.File]::ReadAllText($config)
    $written = (Get-Item $config).LastWriteTimeUtc
    $ms = Assert-ClosesByItself -Session $s -While "Settings was open and output was arriving"
    Assert-True ([IO.File]::ReadAllText($config) -ceq $before) "closing with Settings open changed the config"
    Assert-True ((Get-Item $config).LastWriteTimeUtc -eq $written) "closing with Settings open wrote the config"
    Assert-True (-not (Test-Path ($config + ".tmp"))) "a temporary config file was left behind"
    "closed under the open Settings window: exit code 0 after $ms ms, config unchanged"
}

# ---- close_app_during_an_ai_reply -----------------------------------------------
# The provider sends the first words of a reply and then nothing: the reply's
# thread is in a network read when the app is closed.
if (($ActiveTiers -contains "gate") -and ($Only.Count -eq 0 -or $Only -contains "close_app_during_an_ai_reply")) {
    $cifEvent = 'data: {"choices":[{"delta":{"content":"The first words"}}]}' + "`n`n"
    $cifAi = Start-TelnetResponder -Steps @(
        @{ Expect = '(?s)POST .*say something'; TimeoutMs = 60000 },
        @{ Send = (ConvertTo-TelnetBytes ("HTTP/1.1 200 OK`r`nContent-Type: text/event-stream`r`nTransfer-Encoding: chunked`r`n`r`n" +
                   ("{0:x}`r`n" -f $cifEvent.Length) + $cifEvent + "`r`n")) })
    try {
        Invoke-Case "close_app_during_an_ai_reply" @{
            ai_enabled = $true; ai_provider = "custom"; ai_custom_model = "stand-in"; ai_api_key = "not-a-real-key"
            ai_custom_url = "http://127.0.0.1:$($cifAi.Port)/v1/chat/completions"
        } -ExtraArgs @("--local") -Body {
            param($s)
            [void](Open-NutshellAiPanel -Session $s)
            Send-NutshellAiPrompt -Session $s -Text "say something"
            Assert-True (Wait-ResponderBytes -Responder $cifAi) "the question never reached the stand-in provider"
            Start-Sleep -Milliseconds 1000
            Assert-True ([string]::IsNullOrEmpty($cifAi.State.Failure)) ("the stand-in provider: " + $cifAi.State.Failure)
            $ms = Assert-ClosesByItself -Session $s -While "an AI reply was arriving"
            "closed half way through a reply: exit code 0 after $ms ms"
        }
    } finally { [void](Stop-TelnetResponder -Responder $cifAi) }
}
