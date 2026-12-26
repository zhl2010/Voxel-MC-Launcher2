param(
    [int]$Fps = 15,
    [int]$Seconds = 22,
    [string]$FrameDir = "$PSScriptRoot\raw\frames"
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public struct RCPT { public int X, Y; }
public class RCAPI {
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT2 r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref RCPT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, IntPtr extra);
}
public struct RECT2 { public int Left, Top, Right, Bottom; }
"@

$proc = Get-Process voxel-launcher -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { "NO WINDOW"; exit 1 }
[RCAPI]::SetForegroundWindow($proc.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 400

if (Test-Path $FrameDir) { Remove-Item $FrameDir -Recurse -Force }
New-Item -ItemType Directory -Force $FrameDir | Out-Null

# 采集区域：窗口左上角起 1600x845（避开桌面底部浮窗）
$origin = New-Object RCPT
$origin.X = 0; $origin.Y = 0
[RCAPI]::ClientToScreen($proc.MainWindowHandle, [ref]$origin) | Out-Null
$W = 1600; $H = 845
$script:ORGX = $origin.X
$script:ORGY = $origin.Y
"origin=$($origin.X),$($origin.Y)"
$area = New-Object System.Drawing.Rectangle($origin.X, $origin.Y, $W, $H)
$bmp = New-Object System.Drawing.Bitmap($W, $H)
$g = [System.Drawing.Graphics]::FromImage($bmp)

$codec = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object { $_.MimeType -eq 'image/jpeg' }
$encParams = New-Object System.Drawing.Imaging.EncoderParameters(1)
$encParams.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter([System.Drawing.Imaging.Encoder]::Quality, 88)
$jpeg = [System.Drawing.Imaging.ImageFormat]::Jpeg

function Move-Smooth([int]$x, [int]$y, [int]$steps = 10) {
    $p = [System.Windows.Forms.Cursor]::Position
    $sx = $p.X; $sy = $p.Y
    # 动作表里的坐标是"窗口内坐标"，点击要落到屏幕上就得加上客户区原点
    $tx = $script:ORGX + $x
    $ty = $script:ORGY + $y
    for ($i = 1; $i -le $steps; $i++) {
        [RCAPI]::SetCursorPos([int]($sx + ($tx - $sx) * $i / $steps), [int]($sy + ($ty - $sy) * $i / $steps)) | Out-Null
        Start-Sleep -Milliseconds 12
    }
}

function Do-Click([int]$x, [int]$y) {
    Move-Smooth $x $y
    [RCAPI]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 60
    [RCAPI]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
}

function Do-Scroll([int]$x, [int]$y, [int]$notches) {
    Move-Smooth $x $y
    for ($i = 0; $i -lt [Math]::Abs($notches); $i++) {
        [RCAPI]::mouse_event(0x0800, 0, 0, $(if ($notches -lt 0) { -120 } else { 120 }), [IntPtr]::Zero)
        Start-Sleep -Milliseconds 110
    }
}

# 动作表：按已录制秒数触发
$actions = @(
    @{ t = 0.6;  run = { Do-Click 516 148 } },        # 内容
    @{ t = 2.0;  run = { Do-Scroll 700 600 -3 } },    # 模组列表滚动
    @{ t = 4.0;  run = { Do-Click 665 277 } },        # 资源包
    @{ t = 5.2;  run = { Do-Click 853 277 } },        # 光影包
    @{ t = 6.4;  run = { Do-Click 426 277 } },        # 模组
    @{ t = 8.0;  run = { Do-Click 350 148 } },        # 版本下载
    @{ t = 9.2;  run = { Do-Scroll 600 400 8 } },     # 回到列表顶部
    @{ t = 11.0; run = { Do-Click 355 572 } },        # 选 1.21
    @{ t = 12.4; run = { Do-Click 355 396 } },        # 选 1.21.4
    @{ t = 13.8; run = { Do-Click 434 148 } },        # 已安装
    @{ t = 15.5; run = { Move-Smooth 1200 262 14 } }, # 悬停在实例行
    @{ t = 17.0; run = { Do-Click 75 149 } },         # 游戏大厅
    @{ t = 18.6; run = { Move-Smooth 818 317 16 } }   # 停在「开始游戏」
)
$next = 0

# 先把界面摆回已知起点（下载 → 内容），避免上一轮操作残留导致动作错位
Do-Click 75 181
Start-Sleep -Milliseconds 600
Do-Click 516 148
Start-Sleep -Milliseconds 1200
[RCAPI]::SetCursorPos(760, 700) | Out-Null

$sw = [System.Diagnostics.Stopwatch]::StartNew()
$frame = 0
$interval = 1000.0 / $Fps

while ($true) {
    $elapsed = $sw.Elapsed.TotalSeconds
    if ($elapsed -ge $Seconds) { break }

    while ($next -lt $actions.Count -and $elapsed -ge $actions[$next].t) {
        & $actions[$next].run
        $next++
    }

    $g.CopyFromScreen($area.X, $area.Y, 0, 0, $area.Size)
    $frame++
    $bmp.Save(("{0}\f{1:d4}.jpg" -f $FrameDir, $frame), $codec, $encParams)

    $target = ($frame + 1) * $interval
    $wait = $target - $sw.Elapsed.TotalMilliseconds
    if ($wait -gt 0) { Start-Sleep -Milliseconds ([int]$wait) }
}

$g.Dispose(); $bmp.Dispose()
"frames=$frame dir=$FrameDir"

