# Runs an `app` program in a real window placed off screen, clicks and resizes it,
# and reports memory for the whole process tree against the 45 MB budget, and CPU use.
param([Parameter(Mandatory)][string]$Exe, [string]$Click = '', [int]$Seconds = 6)
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int t, uint f);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
# Pixels, as in -Click "100,149;300,80"
$points = @($Click -split '[,;]' | Where-Object { $_ } | ForEach-Object { [int]$_ })
$p = Start-Process -FilePath $Exe -PassThru -WindowStyle Hidden
$null = $p.Handle
try {
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 100 -and $h -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 50
        $w = [IntPtr]::Zero
        while (($w = [W]::FindWindowEx([IntPtr]::Zero, $w, 'REV_VIEW', [NullString]::Value)) -ne [IntPtr]::Zero) {
            $id = 0; $null = [W]::GetWindowThreadProcessId($w, [ref]$id)
            if ($id -eq $p.Id) { $h = $w; break }
        }
    }
    if ($h -eq [IntPtr]::Zero) { throw 'no window appeared' }
    $null = [W]::SetWindowPos($h, [IntPtr]::Zero, -6000, 0, 0, 0, 0x15)
    $null = [W]::ShowWindow($h, 4)
    $cpu = { param($s) $p.Refresh(); $a = $p.TotalProcessorTime.TotalMilliseconds; Start-Sleep -Seconds $s; $p.Refresh()
             [math]::Round(($p.TotalProcessorTime.TotalMilliseconds - $a) / ($s * 10), 1) }
    Start-Sleep -Milliseconds 800
    "start:       {0}% of one core" -f (& $cpu 2)
    for ($i = 0; $i + 1 -lt $points.Count; $i += 2) {
        $at = [IntPtr](($points[$i + 1] -shl 16) -bor $points[$i])
        $null = [W]::PostMessage($h, 0x200, [IntPtr]::Zero, $at)
        $null = [W]::PostMessage($h, 0x201, [IntPtr]1, $at)
        $null = [W]::PostMessage($h, 0x202, [IntPtr]::Zero, $at)
        Start-Sleep -Milliseconds 500
        "after click: {0}% of one core" -f (& $cpu $Seconds)
    }
    foreach ($s in 700, 1200, 900) { $null = [W]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, $s, 700, 0x16); Start-Sleep -Milliseconds 150 }
    $kids = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" | Where-Object Name -ne 'conhost.exe')
    $p.Refresh()
    $ws = $p.PeakWorkingSet64; $private = $p.PeakPagedMemorySize64
    foreach ($k in $kids) { $q = Get-Process -Id $k.ProcessId; $ws += $q.PeakWorkingSet64; $private += $q.PeakPagedMemorySize64 }
    "memory:      {0:n1} MB peak working set, {1:n1} MB peak private, {2} process(es)" -f ($ws / 1e6), ($private / 1e6), (1 + $kids.Count)
    $null = [W]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not $p.WaitForExit(3000)) { throw 'did not close' }
    "exit code:   $($p.ExitCode)"
    if ($ws -ge 45e6 -or $private -ge 45e6) { 'OVER the 45 MB budget'; exit 1 }
} finally { if (-not $p.HasExited) { $p.Kill() } }
