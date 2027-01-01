# On, off, sleep, user switching and quitting, end to end and without disturbing anyone: runs a preview
# copy (never the keyboard, never your running KeyGlow), sends it the messages Windows would, and reads
# its log. Nothing covers the screen and nothing plays.
param([string]$Exe = "$PSScriptRoot\..\bin\KeyGlow.exe", [string]$Out = "$env:TEMP\keyglow-lifecycle")
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Msg {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint message, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr after, string c, string t);
}
'@
New-Item -ItemType Directory -Force $Out | Out-Null
$failed = 0

function Start-Preview($name) {
    $script:log = Join-Path $Out "$name.log"
    if (Test-Path $script:log) { Remove-Item -LiteralPath $script:log }
    $script:app = Start-Process $Exe -ArgumentList '--preview', '--blank', '--on', '--mode', 'screen', '--log', "`"$($script:log)`"" -PassThru
    Start-Sleep -Milliseconds 1200
    $script:window = [Msg]::FindWindow('KeyGlow.Preview.Window', [NullString]::Value)
    if ($script:window -eq [IntPtr]::Zero) { throw 'the preview window was not found' }
}
function Send($message, $wp, $lp = 0) { [void][Msg]::PostMessage($script:window, $message, [IntPtr]$wp, [IntPtr]$lp) }
function Count($pattern) { @(Get-Content $script:log | Where-Object { $_ -match $pattern }).Count }
function Stop-Preview {
    & $Exe --preview --quit
    if (-not $script:app.WaitForExit(10000)) { Stop-Process -Id $script:app.Id; return $false }
    return $true
}
function Check($ok, $what) {
    if (-not $ok) { $script:failed++ }
    '{0,-5} {1}' -f $(if ($ok) { 'ok' } else { 'WRONG' }), $what
}

$keyDown = 0x100; $space = 0x20; $power = 0x218; $suspend = 4; $resume = 0x12; $session = 0x2B1
$repeat = 0x40000000

Start-Preview 'repeat'
for ($i = 0; $i -lt 6; $i++) { Send $keyDown $space $repeat; Start-Sleep -Milliseconds 450 }
Start-Sleep -Milliseconds 500
Check ((Count ' started') -eq 1 -and (Count ' finished') -eq 0) "a held Space bar does not switch it on and off ($(Count ' started') starts)"
Check (Stop-Preview) 'and it quits'

Start-Preview 'sleep'
Send $power $suspend; Start-Sleep -Milliseconds 800
Check ((Count ' finished') -eq 1) 'going to sleep turns the lights off'
Send $power $resume; Start-Sleep -Milliseconds 800
Send $power $suspend; Start-Sleep -Milliseconds 4500
Check ((Count ' started') -eq 1) "sleeping again right after waking does not start it while asleep ($(Count ' started') starts)"
Send $power $resume; Start-Sleep -Milliseconds 4500
Check ((Count ' started') -eq 2) "waking turns it back on ($(Count ' started') starts)"
[void](Stop-Preview)

Start-Preview 'off-after-wake'
Send $power $suspend; Start-Sleep -Milliseconds 800
Send $power $resume; Start-Sleep -Milliseconds 300
Send $keyDown $space; Start-Sleep -Milliseconds 600   # off or on again, depending on what it shows
Send $keyDown $space; Start-Sleep -Milliseconds 4500  # and back: the user's last word must stand
$before = Count ' started'
Send $keyDown $space; Start-Sleep -Milliseconds 4500
Check ((Count ' started') -eq $before) "turned off shortly after waking, it stays off ($(Count ' started') starts)"
[void](Stop-Preview)

Start-Preview 'session'
Send $session 2; Start-Sleep -Milliseconds 800
Check ((Count ' finished') -eq 1) 'switching to another Windows user turns the lights off'
Send $session 1; Start-Sleep -Milliseconds 1500
Check ((Count ' started') -eq 2) 'and coming back turns them on again'
[void](Stop-Preview)

Start-Preview 'shutdown'
Send 0x16 1; Start-Sleep -Milliseconds 2500   # WM_ENDSESSION: Windows is shutting down
Check ((Count ' started') -eq 1 -and (Count ' finished') -eq 1) "shutting down turns it off for good ($(Count ' started') starts)"
[void](Stop-Preview)

# Coming back to the window must not press anything: Tab to the chosen mode, choose another with a
# number key, leave the window and return.
$ini = Join-Path (Split-Path $Exe) 'keyglow-preview.ini'
Start-Preview 'return'
Send $keyDown 9; Start-Sleep -Milliseconds 400
$button = [Msg]::FindWindowEx($script:window, [IntPtr]::Zero, 'Button', [NullString]::Value)
[void][Msg]::PostMessage($button, $keyDown, [IntPtr]9, [IntPtr]::Zero); Start-Sleep -Milliseconds 400
Send $keyDown 0x33; Start-Sleep -Milliseconds 400   # the 3 key: Sound
# As Alt+Tab would: the window is told it is inactive, the focus leaves the button, and it is told it is back.
$screen = [Msg]::FindWindowEx($script:window, [IntPtr]::Zero, 'Button', 'Screen')
Send 6 0; Start-Sleep -Milliseconds 400
[void][Msg]::PostMessage($screen, $keyDown, [IntPtr]9, [IntPtr]::Zero); Start-Sleep -Milliseconds 400
Send 6 1; Start-Sleep -Milliseconds 800
$mode = (Select-String -LiteralPath $ini -Pattern '^mode=(\d)').Matches[0].Groups[1].Value
Check ($mode -eq '2') "returning to the window keeps the chosen mode (saved mode $mode, Sound is 2)"
[void](Stop-Preview)

Start-Preview 'quit'
$watch = [Diagnostics.Stopwatch]::StartNew()
$quit = Stop-Preview
Check ($quit -and (Count ' finished') -eq 1) "quitting while on hands the keyboard back first ($($watch.ElapsedMilliseconds) ms)"
Start-Preview 'reopen'
& $Exe --preview --quit
Start-Sleep -Milliseconds 30
$second = Start-Process $Exe -ArgumentList '--preview' -PassThru
Start-Sleep -Milliseconds 1500
$second.Refresh()
Check (-not $second.HasExited) 'reopened while still closing, it opens'
if (-not $second.HasExited) { & $Exe --preview --quit; [void]$second.WaitForExit(8000) }

exit $failed
