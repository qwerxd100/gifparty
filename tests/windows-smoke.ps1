# Starts the packaged program on a real Windows desktop, plays a GIF and saves a picture of the screen.
param([string]$App, [string]$Out)
$ErrorActionPreference = 'Stop'
$www = Join-Path $env:RUNNER_TEMP 'www'; New-Item -ItemType Directory -Force $www | Out-Null
magick -delay 40 -size 320x200 gradient:orange-purple gradient:lime-blue "$www/t.gif"
$env:GIFPARTY_ALLOW_HTTP = '1'
$env:GIFPARTY_SHOW_MINE = '1' # one program here is both the sender and the friend
$web = Start-Process python -ArgumentList '-m','http.server','18080','--bind','127.0.0.1','--directory',$www -PassThru -WindowStyle Hidden
$server = Start-Process $App -ArgumentList '--server','18765' -PassThru
$key = 'HKCU:\Software\gifparty\gifparty'; New-Item -Force $key | Out-Null
Set-ItemProperty $key server 'ws://127.0.0.1:18765'; Set-ItemProperty $key channel 'smoke'; Set-ItemProperty $key gifSeconds '60'
Set-ItemProperty $key random 'false' # the bottom right corner
Set-ItemProperty $key placeX '1'
Set-ItemProperty $key placeY '1'
Start-Sleep 3
$client = Start-Process $App -ArgumentList '--play','http://127.0.0.1:18080/t.gif' -PassThru
Start-Sleep 12
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Text; using System.Collections.Generic;
public class W {
  delegate bool P(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(P p, IntPtr l);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr h, int i);
  public struct R { public int Left, Top, Right, Bottom; }
  [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out R r);
  [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] static extern void mouse_event(uint what, int x, int y, uint data, UIntPtr extra);
  public static R Gif(uint pid) { var found = new R(); // the click-through window
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h) && (GetWindowLong(h, -20) & 0x20) != 0) GetWindowRect(h, out found); return true; }, IntPtr.Zero); return found; }
  static void At(int x, int y, uint what) { SetCursorPos(x, y); System.Threading.Thread.Sleep(120); if (what != 0) { mouse_event(what, 0, 0, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(120); } }
  public static void Click(int x, int y) { At(x, y, 2); At(x, y, 4); }
  public static void Drag(int x, int y, int x2, int y2) { At(x, y, 2); for (int i = 1; i <= 5; i++) At(x + (x2 - x) * i / 5, y + (y2 - y) * i / 5, 0); At(x2, y2, 4); }
  public static List<int> Styles(uint pid) { var r = new List<int>();
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid && IsWindowVisible(h)) r.Add(GetWindowLong(h, -20)); return true; }, IntPtr.Zero); return r; }
}
'@
[W]::Click(300, 15) # the title of the program's window: the mouse takes GIFs only while it is in use
Start-Sleep 1
$from = [W]::Gif($client.Id); $x = [int](($from.Left + $from.Right) / 2); $y = [int](($from.Top + $from.Bottom) / 2)
[W]::Drag($x, $y, $x - 300, $y - 200)
Start-Sleep 1
$to = [W]::Gif($client.Id)
"dragged from $($from.Left),$($from.Top) to $($to.Left),$($to.Top)"
$b = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
[System.Drawing.Graphics]::FromImage($bmp).CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
$bmp.Save($Out)
$alive = -not $client.HasExited -and -not $server.HasExited
# WS_EX_TOPMOST 0x8, WS_EX_TRANSPARENT 0x20, WS_EX_LAYERED 0x80000: on top, and clicks go through
$styles = [W]::Styles($client.Id); $styles | ForEach-Object { 'window style 0x{0:X}' -f $_ }
$overlay = @($styles | Where-Object { ($_ -band 0x80028) -eq 0x80028 }).Count
$client, $server, $web | Where-Object { -not $_.HasExited } | Stop-Process
if (-not $alive) { throw 'the program exited' }
if ($overlay -ne 1) { throw "expected one click-through overlay on top, found $overlay" }
if ([Math]::Abs($from.Left - 300 - $to.Left) -gt 3 -or [Math]::Abs($from.Top - 200 - $to.Top) -gt 3) { throw 'the mouse did not move the GIF' }
'OK'
