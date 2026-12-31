# Installs and runs SI Screensaver on a real Windows PC with Chrome, and checks
# what it does. Used by .github/workflows/windows-smoke.yml.
#   -Setup     the installer to test
#   -OldSetup  optional older installer, to test upgrading over it
#   -Shots     folder for screenshots
#   -Scenario  main, dead-first (the first page never loads) or schedule (pages
#              with times and a gap between them)
# It installs, changes the current user's screensaver and uninstalls, so run it
# on a throwaway machine.
param([Parameter(Mandatory)][string]$Setup, [string]$OldSetup, [string]$Shots = 'shots',
      [ValidateSet('main', 'dead-first', 'schedule')][string]$Scenario = 'main')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class W {
  delegate bool Cb(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(Cb c, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr w, Cb c, IntPtr p);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  static string Text(IntPtr h) { var s = new StringBuilder(2048); GetWindowText(h, s, 2048); return s.ToString(); }
  // A visible window by title whose own or child text contains `part`.
  public static IntPtr Find(string title, string part) {
    IntPtr hit = IntPtr.Zero;
    EnumWindows((h, p) => {
      if (!IsWindowVisible(h) || !Text(h).StartsWith(title)) return true;
      bool ok = part == "";
      if (!ok) EnumChildWindows(h, (c, q) => { if (Text(c).Contains(part)) ok = true; return !ok; }, IntPtr.Zero);
      if (ok) hit = h;
      return !ok;
    }, IntPtr.Zero);
    return hit;
  }
}
'@

$App = Join-Path $env:LOCALAPPDATA 'SI Screensaver'
$Ini = Join-Path $App 'settings.ini'
$Log = Join-Path $App 'log.txt'
$Port = 8791
$script:Failed = 0
New-Item -ItemType Directory -Force $Shots | Out-Null

function Check([string]$what, [bool]$ok) {
  if ($ok) { Write-Host "PASS  $what" } else { Write-Host "FAIL  $what"; $script:Failed++ }
}
function Wait-For([scriptblock]$test, [int]$seconds) {
  $end = (Get-Date).AddSeconds($seconds)
  do { if (& $test) { return $true }; Start-Sleep -Milliseconds 300 } while ((Get-Date) -lt $end)
  return $false
}
function Shot([string]$name) {
  try {
    $b = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object Drawing.Bitmap $b.Width, $b.Height
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [Drawing.Point]::Empty, $b.Size)
    $bmp.Save((Join-Path (Resolve-Path $Shots) "$name.jpg"), [Drawing.Imaging.ImageFormat]::Jpeg)
    $g.Dispose(); $bmp.Dispose()
  } catch { Write-Host "no screenshot ${name}: $_" }
}
function Answer([string]$title, [string]$part, [int]$button, [int]$seconds = 20) {
  $ok = Wait-For { [W]::Find($title, $part) -ne [IntPtr]::Zero } $seconds
  if ($ok) { [void][W]::PostMessage([W]::Find($title, $part), 0x111, [IntPtr]$button, [IntPtr]::Zero) }
  return $ok
}
function Install([string]$exe, [string]$version) {
  $p = Start-Process $exe -PassThru
  Check "$version installer asks to install" (Answer 'SI Screensaver Setup' "Install SI Screensaver $version" 1)
  Check "$version installer finishes" (Answer 'SI Screensaver Setup' 'is installed' 6)
  [void]$p.WaitForExit(15000)
  Check "$version settings window opens" (Wait-For { [W]::Find('SI Screensaver', 'dentify') -ne [IntPtr]::Zero } 15)
  Shot "settings-$version"
  Get-Process "SI Screensaver" -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep 1
}
function Write-Settings([string[]]$pages, [int]$closeOn) {
  $t = "[General]`r`nRotateSeconds=8`r`nReloadMinutes=0`r`nCloseOn=$closeOn`r`n" +
       "[Clock]`r`nSeconds=1`r`nMessage=Welcome to the studio`r`nWeatherCity=Portland`r`n" +
       "[Monitor1]`r`nItems=$($pages.Count)`r`n"
  for ($i = 0; $i -lt $pages.Count; $i++) { $t += "Item$($i + 1)=$($pages[$i])`r`n" }
  [IO.File]::WriteAllText($Ini, $t, [Text.Encoding]::Unicode)
}
function Read-Log { if (Test-Path $Log) { try { Get-Content $Log -Raw } catch { '' } } else { '' } }
function Log-Has([string]$pattern, [int]$seconds) { Wait-For { (Read-Log) -match $pattern } $seconds }
function Our-Chrome {
  @(Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" |
    Where-Object { $_.CommandLine -like '*SI Screensaver\Chrome-*' })
}
function Keys([byte[]]$vk) {
  foreach ($k in $vk) { [W]::keybd_event($k, 0, 0, [UIntPtr]::Zero) }
  Start-Sleep -Milliseconds 500
  foreach ($k in $vk) { [W]::keybd_event($k, 0, 2, [UIntPtr]::Zero) }
}

$version = (Get-Item $Setup).VersionInfo.FileVersion -replace '\.0$'
$base = "http://127.0.0.1:$Port"
$server = Start-Process python -ArgumentList "`"$PSScriptRoot\smoke-server.py`"", $Port -PassThru -WindowStyle Hidden

try {
  # --- install, or upgrade over an older version ---
  $before = $null
  if ($OldSetup) {
    Install $OldSetup ((Get-Item $OldSetup).VersionInfo.FileVersion -replace '\.0$')
    Write-Settings @("$base/one 8") 2
    $before = Get-FileHash $Ini
  }
  Install $Setup $version
  if ($before) { Check 'upgrade keeps the settings' ((Get-FileHash $Ini).Hash -eq $before.Hash) }
  Check "installed program is $version" ((Get-Item "$App\SI Screensaver.exe").VersionInfo.FileVersion -like "$version*")
  $active = (Get-ItemProperty 'HKCU:\Control Panel\Desktop').'SCRNSAVE.EXE'
  Check 'it is the active screensaver' ($active -like '*SIScreensaver.scr')

  if ($Scenario -eq 'main') {
  # --- signage: rotation, slow page, dead page, frozen page ---
  Write-Settings @("$base/one 8", "$base/two 8", "$base/slow 8", 'http://127.0.0.1:8799/ 8', "$base/freeze 60") 2
  $sig = Start-Process "$App\SI Screensaver.exe" '/signage' -PassThru
  Check 'Chrome starts' (Log-Has 'started Chrome pid' 20)
  Start-Sleep 7; Shot 'page-one'
  Check 'second page loads' (Log-Has '(?s)loading http\S+/two.*?loaded in' 40)
  Start-Sleep 3; Shot 'page-two'
  Check 'slow page is waited for (8 s or more)' (Log-Has '(?s)loading http\S+/slow[^\n]*\n[^\n]*loaded in ([89]|1\d)\.' 60)
  Check 'dead page is noticed' (Log-Has ':8799/ failed to load' 60)
  Start-Sleep 1; Shot 'after-dead-page'
  Check 'dead page is skipped for the one after it' (Log-Has ':8799/ failed to load\s+\S+ \S+\s+port \d+: loading http\S+/freeze' 15)
  Check 'frozen page is reloaded' (Log-Has 'not responding, reloading' 60)
  Check 'rotation goes on after a page that keeps freezing' (Log-Has '(?s)/freeze.*loading http\S+/one' 60)
  Check 'page control works (no fallback)' (-not ((Read-Log) -match 'using basic control'))
  # Chrome closed or crashed: started again.
  Our-Chrome | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
  Check 'Chrome is restarted after a crash' (Wait-For { ([regex]::Matches((Read-Log), 'started Chrome pid')).Count -ge 2 } 40)
  Keys @(0x41); Start-Sleep 2
  Check 'signage ignores other keys' (-not $sig.HasExited)
  Keys @(0x11, 0x10, 0x51)
  Check 'Ctrl+Shift+Q closes signage' ($sig.WaitForExit(15000))
  Start-Sleep 2
  Check 'no Chrome left behind' ((Our-Chrome).Count -eq 0)
  Write-Host '----- signage log -----'; Write-Host (Read-Log)

  # --- normal screensaver with only the clock, closed by a key ---
  Write-Settings @() 0
  $s = Start-Process "$App\SI Screensaver.exe" '/s' -PassThru
  Start-Sleep 9; Shot 'clock'
  Check 'clock is running' (-not $s.HasExited)
  Keys @(0x41)
  Check 'a key closes the screensaver' ($s.WaitForExit(10000))
  Write-Host '----- clock log -----'; Write-Host (Read-Log)

  }

  if ($Scenario -eq 'dead-first') {
    Write-Settings @('http://127.0.0.1:8799/ 8', "$base/one 8", "$base/two 8") 2
    $sig = Start-Process "$App\SI Screensaver.exe" '/signage' -PassThru
    Check 'dead first page is noticed' (Log-Has 'page failed to load: \S+:8799/' 40)
    Check 'the other pages still show' (Log-Has '(?s)loading http\S+/one.*?loaded in.*?loading http\S+/two.*?loaded in' 40)
    Start-Sleep 3; Shot 'page-two'
    Check 'the dead page is tried again and skipped' (Log-Has '(?s)/two.*:8799/ failed to load.*loading http\S+/one' 30)
  }

  if ($Scenario -eq 'schedule') {
    # Page one for this minute, nothing the next minute, then page two.
    while ((Get-Date).Second -gt 25) { Start-Sleep 1 }
    $t = 0..3 | ForEach-Object { (Get-Date).AddMinutes($_).ToString('HH:mm') }
    Write-Settings @("$($t[0])-$($t[1]) $base/one", "$($t[2])-$($t[3]) $base/two") 2
    $sig = Start-Process "$App\SI Screensaver.exe" '/signage' -PassThru
    Check 'page one shows' (Log-Has 'showing http\S+/one' 20)
    while ((Get-Date).ToString('HH:mm') -ne $t[1]) { Start-Sleep 1 }
    Start-Sleep 5; Shot 'gap'
    Check 'page two loads when its time comes' (Log-Has '(?s)loading http\S+/two.*?loaded in' 75)
    Start-Sleep 3; Shot 'page-two'
  }
  if ($Scenario -ne 'main') {
    Keys @(0x11, 0x10, 0x51)
    Check 'Ctrl+Shift+Q closes signage' ($sig.WaitForExit(15000))
    Write-Host '----- signage log -----'; Write-Host (Read-Log)
  }

  # --- uninstall ---
  $un = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' |
         Where-Object DisplayName -eq 'SI Screensaver')
  Check "listed in Installed apps as $version" ($un.DisplayVersion -eq $version)
  Start-Process ($un.UninstallString -replace '^"([^"]+)".*', '$1') '/uninstall'
  Check 'uninstaller asks first' (Answer 'SI Screensaver Setup' 'Remove SI Screensaver' 1)
  Check 'uninstaller finishes' (Answer 'SI Screensaver Setup' 'has been removed' 1 30)
  Check 'program folder is gone' (-not (Test-Path $App))
} finally {
  Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue
  Get-Process "SI Screensaver" -ErrorAction SilentlyContinue | Stop-Process -Force
}
if ($script:Failed) { throw "$($script:Failed) check(s) failed" }
Write-Host 'All checks passed.'
