param(
    [string]$OutRec = "$PSScriptRoot\raw\rec.mp4",
    [int]$RecSeconds = 24
)

Add-Type @"
using System;
using System.Runtime.InteropServices;
public struct RECPT { public int X, Y; }
public class RECAPI {
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, IntPtr extra);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
"@

$proc = Get-Process voxel-launcher -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { "NO WINDOW"; exit 1 }
[RECAPI]::SetForegroundWindow($proc.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 400

function Move-To([int]$x, [int]$y, [int]$steps = 12) {
    $p = [System.Windows.Forms.Cursor]::Position
    $sx = $p.X; $sy = $p.Y
    for ($i = 1; $i -le $steps; $i++) {
        $nx = [int]($sx + ($x - $sx) * $i / $steps)
        $ny = [int]($sy + ($y - $sy) * $i / $steps)
        [RECAPI]::SetCursorPos($nx, $ny) | Out-Null
        Start-Sleep -Milliseconds 16
    }
}

function Click-At([int]$x, [int]$y, [int]$settle = 500) {
    Move-To $x $y
    Start-Sleep -Milliseconds 120
    [RECAPI]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 70
    [RECAPI]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds $settle
}

function Scroll-At([int]$x, [int]$y, [int]$notches) {
    Move-To $x $y
    $i = 0
    while ($i -lt [Math]::Abs($notches)) {
        $delta = if ($notches -lt 0) { -120 } else { 120 }
        [RECAPI]::mouse_event(0x0800, 0, 0, $delta, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 120
        $i++
    }
}

Add-Type -AssemblyName System.Windows.Forms

$ff = & python -c "import imageio_ffmpeg;print(imageio_ffmpeg.get_ffmpeg_exe())"
$recArgs = @(
    "-y", "-hide_banner", "-loglevel", "error",
    "-f", "gdigrab", "-framerate", "30",
    "-offset_x", "0", "-offset_y", "0", "-video_size", "1600x845",
    "-i", "desktop", "-t", "$RecSeconds",
    "-c:v", "libx264", "-preset", "ultrafast", "-crf", "16",
    "-pix_fmt", "yuv420p", $OutRec
)
$rec = Start-Process -FilePath $ff -ArgumentList $recArgs -PassThru -WindowStyle Hidden

Start-Sleep -Milliseconds 2600   # 等录制稳定

# ---- 动作时间轴 ----
Start-Sleep -Milliseconds 600
Click-At 505 217 900             # 已安装
Click-At 385 217 1200            # 版本下载
Click-At 420 413 900             # 1.21.7
Click-At 420 580 800             # 1.21.4
Click-At 420 692 800             # 1.21.2
Scroll-At 500 600 -3
Start-Sleep -Milliseconds 600
Click-At 505 217 1100            # 已安装
Click-At 1297 525 1200           # JNTM 行的「当前使用」区
Click-At 75 325 1100             # 设置
Start-Sleep -Milliseconds 300

$rec.WaitForExit()
"recorded -> $OutRec"