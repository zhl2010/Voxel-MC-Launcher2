param(
    [int]$WinW = 1600,
    [int]$WinH = 940
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public struct RECT { public int Left, Top, Right, Bottom; }
public struct POINT { public int X, Y; }
public class W2 {
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
}
"@

$proc = Get-Process voxel-launcher -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { "NO WINDOW"; exit 1 }
$h = $proc.MainWindowHandle
[W2]::ShowWindow($h, 9) | Out-Null
[W2]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, $WinW, $WinH, 0x0040) | Out-Null
[W2]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 700

$pt = New-Object POINT
[W2]::ClientToScreen($h, [ref]$pt) | Out-Null
$rc = New-Object RECT
[W2]::GetClientRect($h, [ref]$rc) | Out-Null
"client=$($rc.Right)x$($rc.Bottom) at $($pt.X),$($pt.Y)"