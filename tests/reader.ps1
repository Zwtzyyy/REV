# Reads and uses an app the way a screen reader does: powershell -File reader.ps1 app.exe
# The window starts hidden and is shown off screen, so it never takes the focus.
param([string]$Exe)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -ReferencedAssemblies Accessibility @'
using System; using System.Runtime.InteropServices;
public static class Win {
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string c, string t);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr w, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr w, uint m, IntPtr wp, IntPtr lp);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr w, out uint pid);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr w, ref POINT p);
  [DllImport("user32.dll")] public static extern IntPtr FindWindowExW(IntPtr w, IntPtr after, [MarshalAs(UnmanagedType.LPWStr)] string c, IntPtr t);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr w);
  [DllImport("oleacc.dll")] static extern int AccessibleObjectFromWindow(IntPtr w, uint id, ref Guid iid, [MarshalAs(UnmanagedType.Interface)] out object o);
  public static string Says(IntPtr w) {
    object o; Guid iid = new Guid("618736e0-3c3d-11cf-810c-00aa00389b71");
    Marshal.ThrowExceptionForHR(AccessibleObjectFromWindow(w, 0xfffffffc, ref iid, out o));
    var a = (Accessibility.IAccessible)o;
    return a.get_accName(0) + ": " + a.get_accValue(0);
  }
  public struct POINT { public int x, y; }
}
'@
$A = [System.Windows.Automation.AutomationElement]; $Walk = [System.Windows.Automation.TreeWalker]::ControlViewWalker
function Check($what, $got, $want) { if ("$got" -cne "$want") { throw "${what}: wanted <$want>, got <$got>" }; "ok $what" }
function Kind($e) { $e.Current.ControlType.ProgrammaticName -replace 'ControlType\.' }
function Tree($e, $deep) {
  $k = $Walk.GetFirstChild($e)
  while ($k) {
    if ((Kind $k) -ne 'TitleBar') { ('  ' * $deep) + (Kind $k) + ' ' + $k.Current.Name; Tree $k ($deep + 1) }
    $k = $Walk.GetNextSibling($k)
  }
}
function Get-Named($name) {
  $c = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, $name)
  $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $c)
}
function Get-Using($e, $kind) { $e.GetCurrentPattern(("System.Windows.Automation.${kind}Pattern" -as [type])::Pattern) }
function Wait-For($what, [scriptblock]$f) { for ($i = 0; $i -lt 60; $i++) { if (& $f) { "ok $what"; return }; Start-Sleep -Milliseconds 50 }; throw "never: $what`n$((Tree $root 0) -join "`n")" }

$p = Start-Process -FilePath $Exe -WindowStyle Hidden -PassThru
try {
  $w = [IntPtr]::Zero
  for ($i = 0; $i -lt 200; $i++) {
    $w = [Win]::FindWindowW('REV_VIEW', 'Reader test'); $id = 0
    if ($w -ne [IntPtr]::Zero) { [void][Win]::GetWindowThreadProcessId($w, [ref]$id); if ($id -eq $p.Id) { break } }
    Start-Sleep -Milliseconds 50
  }
  [void][Win]::SetWindowPos($w, [IntPtr]1, -6000, 100, 0, 0, 0x51)
  Start-Sleep -Milliseconds 200
  $root = $A::FromHandle($w)
  $rows = (0..19 | ForEach-Object { "  Text row $_" }) -join "`n"
  Check 'the tree' ((Tree $root 0) -join "`n") (@"
Text Hello
Button Add
Button Close it
CheckBox Loud
Button Gone
Text Volume
Slider Volume
Edit Your name
Button Song Artist
  Button Like
Pane 
$rows
Text clicks 0 Zo$([char]0xeb) 40
Button 
"@ -replace "`r")
  Check 'the window' $root.Current.Name 'Reader test'
  Check 'a disabled button' (Get-Named 'Gone').Current.IsEnabled 'False'

  (Get-Using (Get-Named 'Add') Invoke).Invoke()
  (Get-Using (Get-Named 'Song Artist') Invoke).Invoke()
  (Get-Using (Get-Named 'Like') Invoke).Invoke()
  Wait-For 'pressing' { Get-Named "clicks 111 Zo$([char]0xeb) 40" }

  $loud = Get-Using (Get-Named 'Loud') Toggle
  Check 'not checked' $loud.Current.ToggleState 'Off'
  $loud.Toggle()
  Wait-For 'checking' { $loud.Current.ToggleState -eq 'On' }

  $type = New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Slider)
  $slide = Get-Using ($root.FindFirst('Descendants', $type)) RangeValue
  Check 'the slider' "$($slide.Current.Minimum) $($slide.Current.Value) $($slide.Current.Maximum) $($slide.Current.SmallChange)" '0 40 100 1'
  $slide.SetValue(75)
  Wait-For 'sliding' { Get-Named "clicks 111 Zo$([char]0xeb) 75" }

  $field = Get-Using (Get-Named 'Your name') Value
  Check 'the field' $field.Current.Value "Zo$([char]0xeb)"
  $field.SetValue('Ada')
  Wait-For 'writing' { Get-Named 'clicks 111 Ada 75' }

  $far = Get-Named 'row 15'
  Check 'out of view' $far.Current.IsOffscreen 'True'
  (Get-Using $far ScrollItem).ScrollIntoView()
  Wait-For 'scrolling' { -not $far.Current.IsOffscreen }

  # Where things are: the middle of a button is that button.
  $r = (Get-Named 'Add').Current.BoundingRectangle; $o = New-Object Win+POINT
  [void][Win]::ClientToScreen($w, [ref]$o)
  if ($r.Width -lt 100 -or [Math]::Abs($r.X - $o.x) -gt 1 -or $r.Y -le $o.y) { throw "Add is at $r, the window at $($o.x),$($o.y)" }

  # Writing opened Windows' own typing box. It speaks for itself, under the field's name.
  function Box { [Win]::FindWindowExW($w, [IntPtr]::Zero, 'Edit', [IntPtr]::Zero) }
  Wait-For 'the typing box' { [Win]::IsWindowVisible((Box)) }
  Check 'what it says' ([Win]::Says((Box))) 'Your name: Ada'
  Check 'only once' @((Tree $root 0) | Where-Object { $_ -match '^Edit ' }).Count 0
  # A click elsewhere closes it, and the field is back.
  $at = [IntPtr]((5 -shl 16) -bor 5)
  foreach ($m in 0x200, 0x201, 0x202) { [void][Win]::PostMessageW($w, $m, [IntPtr]([int]($m -eq 0x201)), $at) }
  Wait-For 'leaving it' { (Get-Named 'Your name') -and -not [Win]::IsWindowVisible((Box)) }
  Check 'the field again' (Get-Using (Get-Named 'Your name') Value).Current.Value 'Ada'

  [void][Win]::PostMessageW($w, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
  Check 'closing' $p.WaitForExit(5000) 'True'
  $p.WaitForExit()
  Check 'a clean end' $p.ExitCode 0
} finally { if (-not $p.HasExited) { $p.Kill() } }
