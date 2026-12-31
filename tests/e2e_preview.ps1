# End to end, without touching the keyboard: run the app in preview, paint the whole screen in known
# colours for about 14 seconds, and check what it would have sent to the keys.
param([string]$Exe = "$PSScriptRoot\..\bin\KeyGlow.exe", [string]$Out = "$env:TEMP\keyglow-e2e")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Win {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    public struct RECT { public int Left, Top, Right, Bottom; }
}
'@
[void][Win]::SetProcessDPIAware()
New-Item -ItemType Directory -Force $Out | Out-Null
$log = Join-Path $Out 'run.log'
if (Test-Path $log) { Remove-Item -LiteralPath $log }

function Save-AppWindow($path) {
    $h = [Win]::FindWindow('KeyGlow.Window', $null)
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

$app = Start-Process $Exe -ArgumentList '--preview', '--mode', 'screen', '--log', "`"$log`"" -PassThru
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
    $marks += [pscustomobject]@{ name = $step[0]; at = Get-Date }
    for ($i = 0; $i -lt 20; $i++) { [Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 100 }
    if ($step[0] -eq 'split') { Save-AppWindow (Join-Path $Out 'split.png') }
    $marks[-1] | Add-Member end (Get-Date)
}
$form.Close()
$cpu = (Get-Process -Id $app.Id).TotalProcessorTime.TotalSeconds
& $Exe --quit
if (-not $app.WaitForExit(5000)) { throw 'the app did not quit' }

# The last update logged during each step is what the keys would be showing.
$lines = Get-Content $log
$frames = foreach ($l in $lines) {
    if ($l -match '^(\S+ \S+) screen (#\w{6}) (#\w{6}) (#\w{6}) (#\w{6}) write=(\d+)ms delay=(\d+)ms') {
        [pscustomobject]@{ at = [datetime]::ParseExact($matches[1], 'yyyy-MM-dd HH:mm:ss.fff', $null); zones = "$($matches[2]) $($matches[3]) $($matches[4]) $($matches[5])"; delay = [int]$matches[7] }
    }
}
$expected = @{ red = '#FF0000 #FF0000 #FF0000 #FF0000'; green = '#00FF00 #00FF00 #00FF00 #00FF00'; blue = '#0000FF #0000FF #0000FF #0000FF'; white = '#FFFFFF #FFFFFF #FFFFFF #FFFFFF'; black = '#000000 #000000 #000000 #000000' }
$failed = 0
foreach ($m in $marks) {
    $inStep = @($frames | Where-Object { $_.at -ge $m.at -and $_.at -le $m.end })
    $got = if ($inStep) { $inStep[-1].zones } else { '(no update)' }
    $delay = if ($inStep) { $inStep[0].delay } else { 0 }
    if ($m.name -eq 'split') { $z = $got -split ' '; $ok = $z[0] -eq '#FF0000' -and $z[1] -eq '#FF0000' -and $z[3] -eq '#0000FF' }
    else { $ok = $got -eq $expected[$m.name] }
    if (-not $ok) { $failed++ }
    '{0,-6} {1}  first reaction {2} ms  {3}' -f $m.name, $got, $delay, $(if ($ok) { 'ok' } else { 'WRONG' })
}
"app CPU time during the run: $([math]::Round($cpu, 2)) s"
$lines | Where-Object { $_ -match 'started|finished|stopped|backing' }
"screenshots in $Out"
exit $failed
