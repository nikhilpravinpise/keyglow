# End to end, without touching the keyboard: run the app in preview, paint the whole screen in known
# colours for about 20 seconds, play a tone, and check what it would have sent to the keys. Leave the mouse
# and keyboard alone meanwhile. -SoundOnly runs just the part that does not cover the screen.
param([string]$Exe = "$PSScriptRoot\..\bin\KeyGlow.exe", [string]$Out = "$env:TEMP\keyglow-e2e", [switch]$SoundOnly)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Win {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint message, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int ht, uint flags);
    public struct RECT { public int Left, Top, Right, Bottom; }
}
'@
[void][Win]::SetProcessDPIAware()
New-Item -ItemType Directory -Force $Out | Out-Null
$log = Join-Path $Out 'run.log'
if (Test-Path $log) { Remove-Item -LiteralPath $log }

function Save-AppWindow($path) {
    $h = [Win]::FindWindow('KeyGlow.Preview.Window', [NullString]::Value)
    if ($h -eq [IntPtr]::Zero) { throw 'the KeyGlow window was not found' }
    $r = New-Object Win+RECT
    [void][Win]::GetWindowRect($h, [ref]$r)
    $bmp = New-Object Drawing.Bitmap ($r.Right - $r.Left), ($r.Bottom - $r.Top)
    $g = [Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [void][Win]::PrintWindow($h, $dc, 2)
    $g.ReleaseHdc($dc)
    $bmp.Save($path)
    $g.Dispose(); $bmp.Dispose()
}

$failed = 0
if (-not $SoundOnly) {
$app = Start-Process $Exe -ArgumentList '--preview', '--capturable', '--mode', 'screen', '--log', "`"$log`"" -PassThru
Start-Sleep -Milliseconds 900
Save-AppWindow (Join-Path $Out 'off.png')
Stop-Process -Id $app.Id
Start-Sleep -Milliseconds 300
$app = Start-Process $Exe -ArgumentList '--preview', '--on', '--mode', 'screen', '--log', "`"$log`"" -PassThru
Start-Sleep -Milliseconds 900

$bounds = [Windows.Forms.Screen]::PrimaryScreen.Bounds
$form = New-Object Windows.Forms.Form -Property @{ FormBorderStyle = 'None'; StartPosition = 'Manual'; Bounds = $bounds; TopMost = $true; ShowInTaskbar = $false }
$right = New-Object Windows.Forms.Panel -Property @{ Left = [int]($bounds.Width / 2); Top = 0; Width = [int]($bounds.Width / 2); Height = $bounds.Height; Visible = $false }
$form.Controls.Add($right)
$form.Show()

$marks = @()
foreach ($step in @(@('red', 'Red', $null), @('green', 'Lime', $null), @('blue', 'Blue', $null), @('split', 'Red', 'Blue'), @('white', 'White', $null), @('black', 'Black', $null))) {
    $form.BackColor = [Drawing.Color]::$($step[1])
    if ($step[2]) { $right.BackColor = [Drawing.Color]::$($step[2]); $right.Visible = $true } else { $right.Visible = $false }
    $form.Refresh()
    # During the split, KeyGlow's own window sits on top of the blue half: it must not see itself.
    $own = [Win]::FindWindow('KeyGlow.Preview.Window', [NullString]::Value)
    if ($step[0] -eq 'split') { [void][Win]::SetWindowPos($own, [IntPtr](-1), [int]($bounds.Width * 0.62), [int]($bounds.Height * 0.12), 0, 0, 0x11) }
    else { [void][Win]::SetWindowPos($own, [IntPtr](-2), 0, 0, 0, 0, 0x13); $form.BringToFront() }
    $marks += [pscustomobject]@{ name = $step[0]; at = Get-Date }
    for ($i = 0; $i -lt 20; $i++) { [Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 100 }
    if ($step[0] -eq 'split') { Save-AppWindow (Join-Path $Out 'split.png') }
    $marks[-1] | Add-Member end (Get-Date)
}
$form.Close()
$cpu = (Get-Process -Id $app.Id).TotalProcessorTime.TotalSeconds
& $Exe --preview --quit
if (-not $app.WaitForExit(5000)) { throw 'the app did not quit' }

# The last update logged during each step is what the keys would be showing.
$lines = Get-Content $log
$frames = foreach ($l in $lines) {
    if ($l -match '^(\S+ \S+) screen (#\w{6}) (#\w{6}) (#\w{6}) (#\w{6}) write=(\d+)ms delay=(\d+)ms') {
        [pscustomobject]@{ at = [datetime]::ParseExact($matches[1], 'yyyy-MM-dd HH:mm:ss.fff', $null); zones = "$($matches[2]) $($matches[3]) $($matches[4]) $($matches[5])"; delay = [int]$matches[7] }
    }
}
$expected = @{ split = '#FF0000 #FF0000 #3500FF #0000FF'; red = '#FF0000 #FF0000 #FF0000 #FF0000'; green = '#00FF00 #00FF00 #00FF00 #00FF00'; blue = '#0000FF #0000FF #0000FF #0000FF'; white = '#FFFFFF #FFFFFF #FFFFFF #FFFFFF'; black = '#000000 #000000 #000000 #000000' }
foreach ($m in $marks) {
    $inStep = @($frames | Where-Object { $_.at -ge $m.at -and $_.at -le $m.end })
    $got = if ($inStep) { $inStep[-1].zones } else { '(no update)' }
    $delay = if ($inStep) { $inStep[0].delay } else { 0 }
    $ok = $got -eq $expected[$m.name]
    if (-not $ok) { $failed++ }
    '{0,-6} {1}  first reaction {2} ms  {3}' -f $m.name, $got, $delay, $(if ($ok) { 'ok' } else { 'WRONG' })
}
"app CPU time during the run: $([math]::Round($cpu, 2)) s"
$lines | Where-Object { $_ -match 'started|finished|stopped|backing' }

}

# Second run, Auto mode: the hotkey turns it on, and a black picture with sound playing (what Netflix
# looks like to a capture; --blank fakes it so the screen stays yours) makes it follow the sound.
$log2 = Join-Path $Out 'auto.log'
if (Test-Path $log2) { Remove-Item -LiteralPath $log2 }
$wav = Join-Path $Out 'pulse.wav'
$rate = 22050; $count = $rate * 8
$w = New-Object IO.BinaryWriter ([IO.File]::Create($wav))
$w.Write([Text.Encoding]::ASCII.GetBytes('RIFF')); $w.Write([int](36 + $count * 2)); $w.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt '))
$w.Write([int]16); $w.Write([int16]1); $w.Write([int16]1); $w.Write([int]$rate); $w.Write([int]($rate * 2)); $w.Write([int16]2); $w.Write([int16]16)
$w.Write([Text.Encoding]::ASCII.GetBytes('data')); $w.Write([int]($count * 2))
for ($i = 0; $i -lt $count; $i++) {
    $beat = if (($i % ($rate / 2)) -lt ($rate / 5)) { 1 } else { 0.1 }
    $w.Write([int16](4000 * $beat * [math]::Sin(6.2831853 * 90 * $i / $rate)))
}
$w.Close()

$app = Start-Process $Exe -ArgumentList '--preview', '--capturable', '--blank', '--mode', 'auto', '--log', "`"$log2`"" -PassThru
Start-Sleep -Milliseconds 900
Add-Type 'using System.Runtime.InteropServices; public static class Keys { [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, int e); }'
function Send-Hotkey { foreach ($k in 0x11, 0x10, 0x12, 0x4C) { [Keys]::keybd_event($k, 0, 0, 0) }; foreach ($k in 0x4C, 0x12, 0x10, 0x11) { [Keys]::keybd_event($k, 0, 2, 0) } }
Send-Hotkey
Start-Sleep -Milliseconds 800
$player = New-Object Media.SoundPlayer $wav
$player.Play()
Start-Sleep -Seconds 6
Save-AppWindow (Join-Path $Out 'sound.png')
$player.Stop()
Send-Hotkey
Start-Sleep -Milliseconds 800
& $Exe --preview --quit
if (-not $app.WaitForExit(5000)) { throw 'the app did not quit' }
$auto = Get-Content $log2
$lit = @($auto | Where-Object { $_ -match ' sound ' -and $_ -match '#(?!000000)\w{6}' }).Count
$on = @($auto | Where-Object { $_ -match 'started' }).Count
$off = @($auto | Where-Object { $_ -match 'finished' }).Count
"hotkey: turned on $on time(s), off $off time(s)  $(if ($on -eq 1 -and $off -eq 1) { 'ok' } else { $failed++; 'WRONG' })"
"black screen with sound: $lit lit sound updates  $(if ($lit -ge 10) { 'ok' } else { $failed++; 'WRONG' })"
# The keys bounce: every zone reaches full on the beat and falls to a soft glow between beats.
$shades = @($auto | Where-Object { $_ -match ' sound (#\w{6}) (#\w{6}) (#\w{6}) (#\w{6}) ' } | ForEach-Object {
    $null = $_ -match ' sound (#\w{6}) (#\w{6}) (#\w{6}) (#\w{6}) '
    , @(1..4 | ForEach-Object { $hex = $matches[$_]; (1, 3, 5 | ForEach-Object { [Convert]::ToInt32($hex.Substring($_, 2), 16) } | Measure-Object -Maximum).Maximum })
})
foreach ($z in 0..3) {
    $range = $shades | ForEach-Object { $_[$z] } | Measure-Object -Minimum -Maximum
    $ok = $range.Maximum -ge 250 -and $range.Minimum -ge 25 -and $range.Minimum -le 45
    if (-not $ok) { $failed++ }
    "zone $($z + 1) brightness while the tone pulses: $($range.Minimum) to $($range.Maximum) of 255  $(if ($ok) { 'ok' } else { 'WRONG' })"
}

# Third run, Both mode (chosen with the 4 key): the screen picks the colour, the tone drives the brightness.
$log3 = Join-Path $Out 'both.log'
if (Test-Path $log3) { Remove-Item -LiteralPath $log3 }
if (-not $SoundOnly) {
    $form = New-Object Windows.Forms.Form -Property @{ FormBorderStyle = 'None'; StartPosition = 'Manual'; Bounds = [Windows.Forms.Screen]::PrimaryScreen.Bounds; TopMost = $true; ShowInTaskbar = $false; BackColor = [Drawing.Color]::Red }
    $form.Show(); $form.Refresh()
    $app = Start-Process $Exe -ArgumentList '--preview', '--on', '--mode', 'screen', '--log', "`"$log3`"" -PassThru
    Start-Sleep -Milliseconds 900
    [void][Win]::PostMessage([Win]::FindWindow('KeyGlow.Preview.Window', [NullString]::Value), 0x100, [IntPtr]0x34, [IntPtr]0)
    $player.Play()
    for ($i = 0; $i -lt 50; $i++) { [Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 100 }
    $player.Stop()
    & $Exe --preview --quit
    if (-not $app.WaitForExit(5000)) { throw 'the app did not quit' }
    $form.Close()
    $both = @(Get-Content $log3 | Where-Object { $_ -match ' both #' } | Select-Object -Skip 3)
    $reds = @($both | ForEach-Object { [regex]::Matches($_, '#(\w{6})') | ForEach-Object { $_.Groups[1].Value } })
    $off = @($reds | Where-Object { $_.Substring(2) -ne '0000' }).Count
    $range = $reds | ForEach-Object { [Convert]::ToInt32($_.Substring(0, 2), 16) } | Measure-Object -Minimum -Maximum
    $ok = $both.Count -ge 10 -and $off -eq 0 -and $range.Maximum -ge 250 -and $range.Minimum -ge 25 -and $range.Minimum -le 45
    if (-not $ok) { $failed++ }
    "both mode on a red screen: $($both.Count) updates, $off not pure red, brightness $($range.Minimum) to $($range.Maximum)  $(if ($ok) { 'ok' } else { 'WRONG' })"
}
"screenshots in $Out"
exit $failed
