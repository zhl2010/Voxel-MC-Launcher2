param(
    [string]$Out = "$PSScriptRoot\raw\shot.png",
    [int]$ClickX = -1,
    [int]$ClickY = -1,
    [int]$WaitMs = 700
)

Add-Type -AssemblyName System.Drawing
if (-not ("SHOTAPI" -as [type])) {
Add-Type @"
using System;
using System.Runtime.InteropServices;
public struct SHOTRECT { public int Left, Top, Right, Bottom; }
public struct SHOTPOINT { public int X, Y; }
public class SHOTAPI {
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out SHOTRECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref SHOTPOINT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
}
"@
}

$proc = Get-Process voxel-launcher -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { "NO WINDOW"; exit 1 }
$h = $proc.MainWindowHandle
[SHOTAPI]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 250

$pt = New-Object SHOTPOINT
[SHOTAPI]::ClientToScreen($h, [ref]$pt) | Out-Null
$rc = New-Object SHOTRECT
[SHOTAPI]::GetClientRect($h, [ref]$rc) | Out-Null
$w = $rc.Right - $rc.Left
$hh = $rc.Bottom - $rc.Top

if ($ClickX -ge 0) {
    [SHOTAPI]::SetCursorPos($pt.X + $ClickX, $pt.Y + $ClickY) | Out-Null
    Start-Sleep -Milliseconds 80
    [SHOTAPI]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    [SHOTAPI]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    [SHOTAPI]::SetCursorPos($pt.X + $w - 40, $pt.Y - 30) | Out-Null
    Start-Sleep -Milliseconds $WaitMs
}

New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
$bmp = New-Object System.Drawing.Bitmap($w, $hh)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($pt.X, $pt.Y, 0, 0, (New-Object System.Drawing.Size($w, $hh)))
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
"client=${w}x${hh} -> $Out"