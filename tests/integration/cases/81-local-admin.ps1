# 81-local-admin.ps1 -- the administrator local shell (docs/superpowers/specs/
# 2026-12-26-admin-local-shell-design.md). Dot-sourced by Run-Integration.ps1.
#
# No test can answer Windows's permission prompt, so these cases run
# build\win\nutshell-it.exe (make harness-exe), whose launch reads
# NUTSHELL_ADMIN_SEAM: "refuse" answers No, "plain" starts the helper without
# raising it. The form, the saved setting, the pipe and the shell are the real
# ones. Without that exe the cases are skipped.

$script:AdminItExe = Join-Path (Split-Path -Parent $Exe) "nutshell-it.exe"
$script:IDC_RUN_NORMAL_IT = 1033
$script:IDC_RUN_ADMIN_IT  = 1034

function Invoke-AdminSeamCase {
    <# One case on the harness exe with the seam set to -Seam (see 97-voice.ps1 for
       why $Exe is assigned here). #>
    param([string] $Name, [string] $Seam, [hashtable] $Settings, [string[]] $ExtraArgs,
          [hashtable[]] $ExtraProfiles, [scriptblock] $Body)
    if ($ActiveTiers -notcontains "gate") { return }
    if ($Only.Count -gt 0 -and $Only -notcontains $Name) { return }
    if (-not (Test-Path $script:AdminItExe)) { Write-Host ("[SKIP] " + $Name + " -- build\win\nutshell-it.exe missing (make harness-exe)"); return }
    $Exe = $script:AdminItExe
    $before = $env:NUTSHELL_ADMIN_SEAM
    $env:NUTSHELL_ADMIN_SEAM = $Seam
    try {
        Invoke-Case -Name $Name -Settings $Settings -Body $Body -ExtraArgs $ExtraArgs -ExtraProfiles $ExtraProfiles
    } finally { $env:NUTSHELL_ADMIN_SEAM = $before }
}

function Get-AdminSavedProfile {
    param($Session, [string] $Name)
    $cfg = [IO.File]::ReadAllText((Join-Path $Session.Env.Root "nutshell.config")) | ConvertFrom-Json
    return @($cfg.profiles | Where-Object { $_.name -eq $Name })[0]
}

function Get-AdminHelpers {
    <# The administrator helpers of this case's own exe. #>
    param($Session)
    @(Get-CimInstance Win32_Process -Filter "Name='nutshell.exe'" |
      Where-Object { $_.ExecutablePath -eq $Session.Env.Exe -and $_.CommandLine -match "--admin-shell" })
}

# Auto-approve is on by default here, so the cases see that an administrator tab
# starts with it off.
$adminSettings = @{ debug_enabled = $true; debug_log_dir = "debuglogs"
                    ai_enabled = $true; ai_api_key = ""; ai_policy_default = "read/read" }

# ---- local_shell_admin: the switch is saved, stays saved, and runs the shell ----
Invoke-AdminSeamCase -Name "local_shell_admin" -Seam "plain" -Settings $adminSettings -ExtraArgs @("-nc") `
    -ExtraProfiles @(@{ name = "Shell"; kind = "local"; shell = "powershell.exe -NoLogo -NoProfile" },
                     @{ name = "Plain"; kind = "local"; shell = "cmd.exe" }) -Body {
    param($s)
    $dlg = Open-NutshellSessionManager -Session $s
    $list = Get-NutshellControl -Dialog $dlg -Id 1000
    $at = [array]::IndexOf(@(Get-NutshellListItems -Control $list), "Shell")
    Assert-True ($at -ge 0) "the profile 'Shell' is not in the list"
    Select-NutshellListItem -Control $list -Index $at
    $normal = Get-NutshellControl -Dialog $dlg -Id $script:IDC_RUN_NORMAL_IT
    $admin  = Get-NutshellControl -Dialog $dlg -Id $script:IDC_RUN_ADMIN_IT
    Assert-True ((Get-NutshellCheckbox -Control $normal) -and -not (Get-NutshellCheckbox -Control $admin)) `
        "a session saved without the setting does not open as Normal"
    Save-NutshellScreenshot -Session $s -Hwnd $dlg.ToInt64() -Path (Join-Path $Artifacts "local_shell_admin-form-normal.png") | Out-Null

    # Edit, press Administrator, Save: the file, the row and the form all say so.
    Invoke-NutshellButton -Control (Get-NutshellControl -Dialog $dlg -Id 1002)
    Invoke-NutshellButton -Control $admin
    Assert-True ((Get-NutshellCheckbox -Control $admin) -and -not (Get-NutshellCheckbox -Control $normal)) `
        "pressing Administrator did not move the switch"
    Invoke-NutshellButton -Control (Get-NutshellControl -Dialog $dlg -Id 1018)
    Assert-True ((Get-AdminSavedProfile $s "Shell").run_as_admin -eq $true) "Save did not write run_as_admin"

    # Another session and back again: the switch follows the session.
    Select-NutshellListItem -Control $list -Index ([array]::IndexOf(@(Get-NutshellListItems -Control $list), "it"))
    Select-NutshellListItem -Control $list -Index $at
    Assert-True (Get-NutshellCheckbox -Control $admin) "the switch did not come back as Administrator"
    Save-NutshellScreenshot -Session $s -Hwnd $dlg.ToInt64() -Path (Join-Path $Artifacts "local_shell_admin-form-admin.png") | Out-Null

    # Save it under another name, as a new session (Yes) and as a rename (No):
    # both stay administrator sessions.
    foreach ($r in @(@("Shell copy", "Yes"), @("Shell renamed", "No"))) {
        Select-NutshellListItem -Control $list -Index $at
        Invoke-NutshellButton -Control (Get-NutshellControl -Dialog $dlg -Id 1002)
        Set-NutshellControlText -Control (Get-NutshellControl -Dialog $dlg -Id 1010) -Text $r[0]
        # Posted: the click only returns once the question is answered.
        [NutshellNative]::PostMessage((Get-NutshellControl -Dialog $dlg -Id 1018), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        $q = Wait-NutshellDialog -Session $s -Title "Save Profile" -TimeoutSec 5
        Assert-True ($q -ne [IntPtr]::Zero) "no question after changing the name"
        Close-NutshellDialog -Dialog $q -Button $r[1]
        Assert-True ((Get-AdminSavedProfile $s $r[0]).run_as_admin -eq $true) "saving as '$($r[0])' lost run_as_admin"
    }
    Select-NutshellListItem -Control $list -Index $at

    # Connect: waiting, then a shell in the helper.
    [NutshellNative]::PostMessage($dlg, $WM_COMMAND, [IntPtr]1, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 900
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_shell_admin-waiting.png") | Out-Null
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern "shell\.resolve .*admin=1" -TimeoutSec 20) "the administrator shell never started"
    Assert-True (@(Get-AdminHelpers $s).Count -eq 1) "expected one helper process"
    Start-NutshellLogging -Session $s | Out-Null
    Wait-NutshellPowerShellPrompt -Session $s
    Send-NutshellLine -Session $s -Line 'Write-Output ("ADMIN_" + "TAB")'
    Assert-True (Wait-NutshellLog -Session $s -Pattern "ADMIN_TAB" -TimeoutSec 15) "the administrator shell printed nothing"
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_shell_admin-running.png") | Out-Null

    # `exit` ends the tab and the helper; reconnecting asks again and stays administrator.
    Send-NutshellLine -Session $s -Line "exit"
    Start-Sleep -Seconds 2
    Assert-True (@(Get-AdminHelpers $s).Count -eq 0) "the helper outlived its shell"
    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 4000
    Assert-True (@(Get-AdminHelpers $s).Count -eq 1) "the reconnect did not start an administrator shell"

    # Ending Nutshell ends the helper.
    $helper = @(Get-AdminHelpers $s)[0].ProcessId
    Stop-Nutshell -Session $s
    $deadline = (Get-Date).AddSeconds(5)
    while ((Get-Date) -lt $deadline -and (Get-Process -Id $helper -ErrorAction SilentlyContinue)) { Start-Sleep -Milliseconds 100 }
    Assert-True (-not (Get-Process -Id $helper -ErrorAction SilentlyContinue)) "the helper outlived Nutshell"

    # A new Nutshell opens the saved session, by name, as administrator.
    $s2 = Start-Nutshell -Env $s.Env -ExtraArgs @("-sn", "Shell renamed")
    try {
        Assert-True (Wait-NutshellDebugLog -Session $s2 -Pattern "shell\.resolve .*admin=1" -TimeoutSec 20) "after a restart the session was not an administrator shell"
        Open-NutshellAiPanel -Session $s2 | Out-Null
        Assert-True (-not (Get-NutshellAiPolicy -Session $s2).Auto) "Auto-approve is on in a new administrator tab"
        [NutshellNative]::PostMessage((Get-NutshellAiPanel -Session $s2), $WM_COMMAND, [IntPtr]4015, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 300
        Assert-True (Get-NutshellAiPolicy -Session $s2).Auto "Auto-approve cannot be turned on for an administrator tab"
    } finally { Stop-Nutshell -Session $s2 }

    # The default still counts in a normal tab.
    $s3 = Start-Nutshell -Env $s.Env -ExtraArgs @("-sn", "Plain")
    try {
        Assert-True (Wait-NutshellDebugLog -Session $s3 -Pattern "shell\.resolve .*admin=0" -TimeoutSec 20) "the normal session did not start as a normal shell"
        Open-NutshellAiPanel -Session $s3 | Out-Null
        Assert-True (Get-NutshellAiPolicy -Session $s3).Auto "the Auto-approve default did not reach a normal tab"
    } finally { Stop-Nutshell -Session $s3 }
    "the switch was saved, survived another selection, a copy, a rename, a reconnect and a restart; the shell ran in one helper, which ended with the shell and with Nutshell; Auto-approve started off in it and on, as set, in a normal tab"
}

# ---- local_shell_admin_refused: No on the prompt leaves a tab that says so -------
Invoke-AdminSeamCase -Name "local_shell_admin_refused" -Seam "refuse" -Settings $adminSettings -ExtraArgs @("-sn", "Shell") `
    -ExtraProfiles @(@{ name = "Shell"; kind = "local"; run_as_admin = $true }) -Body {
    param($s)
    Assert-True (Wait-NutshellDebugLog -Session $s -Pattern "shell\.start_failed .*Permission was not given" -TimeoutSec 15) "the refusal was not reported"
    Start-Sleep -Milliseconds 500
    Save-NutshellScreenshot -Session $s -Path (Join-Path $Artifacts "local_shell_admin_refused.png") | Out-Null
    Assert-True (@(Get-AdminHelpers $s).Count -eq 0) "a helper is running after a refusal"
    # Disconnected, so the same command tries again (no "Disconnect?" question).
    Send-NutshellCommand -Session $s -Id 2003 -SettleMs 2500
    Assert-True ((Wait-NutshellDialog -Session $s -TimeoutSec 1) -eq [IntPtr]::Zero) "a dialog appeared on the second try"
    $n = [regex]::Matches((Get-NutshellDebugLogText -Session $s), "shell\.start_failed").Count
    Assert-True ($n -eq 2) "expected a second refusal, the log has $n"
    "the refused prompt left a disconnected tab that says why, with no helper, and could be tried again"
}

# ---- local_shell_admin_ctrl_c_inherited: the same fault through the helper -------
Invoke-IgnoringCtrlC {
    Invoke-AdminSeamCase -Name "local_shell_admin_ctrl_c_inherited" -Seam "plain" -Settings $adminSettings -ExtraArgs @("-sn", "Shell") `
        -ExtraProfiles @(@{ name = "Shell"; kind = "local"; run_as_admin = $true; shell = "powershell.exe -NoLogo -NoProfile" }) -Body {
        param($s)
        Assert-True (Wait-NutshellDebugLog -Session $s -Pattern "shell\.resolve .*admin=1" -TimeoutSec 20) "the administrator shell never started"
        Start-NutshellLogging -Session $s | Out-Null
        Wait-NutshellPowerShellPrompt -Session $s
        Assert-NutshellCtrlCInterrupts -Session $s
        "Ctrl+C interrupted Start-Sleep 30 in the helper's shell although Nutshell was started ignoring Ctrl+C"
    }
}
