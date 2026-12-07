param(
    [string]$Out = "$PSScriptRoot\raw\home.png",
    [int]$ClickX = -1,
    [int]$ClickY = -1,
    [int]$WaitMs = 700
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public struct RECT { public int Left, Top, Right, Bottom; }
public struct POINT { public int X, Y; }
public class W {
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern IntPtr FindWindow(string cls, string name);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
}
"@

$proc = Get-Process voxel-launcher -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { "NO WINDOW"; exit 1 }
$h = $proc.MainWindowHandle

[W]::ShowWindow($h, 9) | Out-Null      # SW_RESTORE
[W]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 1296, 759, 0x0040) | Out-Null
[W]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500

$pt = New-Object POINT
$pt.X = 0; $pt.Y = 0
[W]::ClientToScreen($h, [ref]$pt) | Out-Null
$rc = New-Object RECT
[W]::GetClientRect($h, [ref]$rc) | Out-Null
$w = $rc.Right - $rc.Left
$hh = $rc.Bottom - $rc.Top

if ($ClickX -ge 0) {
    [W]::SetCursorPos($pt.X + $ClickX, $pt.Y + $ClickY) | Out-Null
    Start-Sleep -Milliseconds 80
    [W]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    [W]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    [W]::SetCursorPos($pt.X + 640, $pt.Y - 40) | Out-Null
    Start-Sleep -Milliseconds $WaitMs
}

New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
$bmp = New-Object System.Drawing.Bitmap($w, $hh)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($pt.X, $pt.Y, 0, 0, (New-Object System.Drawing.Size($w, $hh)))
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()

"client=${w}x${hh} at $($pt.X),$($pt.Y) -> $Out"