import os
import subprocess
import sys
import imageio_ffmpeg

FF = imageio_ffmpeg.get_ffmpeg_exe()
ROOT = os.path.dirname(os.path.abspath(__file__))
RAW = os.path.join(ROOT, "raw")
TMP = os.path.join(ROOT, "_seg")
os.makedirs(TMP, exist_ok=True)

FONT_B = "C\\:/Windows/Fonts/msyhbd.ttc"
FONT_R = "C\\:/Windows/Fonts/msyh.ttc"
ACCENT = "0xA7F36C"

W, H, FPS = 1920, 1080, 30


def run(args):
    proc = subprocess.run([FF, "-y", "-hide_banner", "-loglevel", "error"] + args,
                          capture_output=True, text=True)
    if proc.returncode != 0:
        print(proc.stderr[-3000:])
        sys.exit(1)


def scene_image(img, seconds, caption, out, zoom_from=1.0, zoom_to=1.06):
    frames = int(seconds * FPS)
    step = (zoom_to - zoom_from) / frames
    # 截图按原比例缩到 1600 宽居中放置，四周留黑，字幕放在画面下面那条黑边里，
    # 不去盖住界面本身。
    vf = (
        f"scale=3840:-2:force_original_aspect_ratio=increase,"
        f"crop=3840:2248,"
        f"zoompan=z='min({zoom_from}+{step:.6f}*on,{zoom_to})':"
        f"x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':d={frames}:s=1600x937:fps={FPS},"
        f"pad=1920:1080:160:40:color=0x0A0B0B,"
        f"drawbox=x=160:y=40:w=1600:h=937:color=0x1E211E:t=2,"
        f"drawtext=fontfile='{FONT_B}':text='{caption}':fontcolor=white:fontsize=46:"
        f"x=(w-text_w)/2:y=996,"
        f"fade=t=in:st=0:d=0.35,fade=t=out:st={seconds - 0.35:.2f}:d=0.35,"
        f"format=yuv420p"
    )
    run(["-loop", "1", "-i", img, "-vf", vf, "-frames:v", str(frames),
         "-r", str(FPS), "-c:v", "libx264", "-preset", "medium", "-crf", "18", out])


def scene_card(seconds, out, body, caption=None):
    frames = int(seconds * FPS)
    filters = [f"format=yuv420p"]
    filters.append(
        f"drawtext=fontfile='{FONT_R}':text='{body}':fontcolor=white:fontsize=54:"
        f"x=(w-text_w)/2:y=(h-text_h)/2-40"
    )
    if caption:
        filters.append(
            f"drawtext=fontfile='{FONT_R}':text='{caption}':fontcolor=0x9CB3A0:fontsize=34:"
            f"x=(w-text_w)/2:y=(h-text_h)/2+80"
        )
    filters.append(f"fade=t=in:st=0:d=0.5")
    filters.append(f"fade=t=out:st={seconds - 0.5:.2f}:d=0.5")
    vf = ",".join(filters)
    run(["-f", "lavfi", "-i", f"color=c=0x0A0B0B:s={W}x{H}:r={FPS}:d={seconds}",
         "-vf", vf, "-frames:v", str(frames), "-c:v", "libx264", "-preset", "medium",
         "-crf", "18", out])


def title_card(seconds, out):
    frames = int(seconds * FPS)
    vf = ",".join([
        "format=yuv420p",
        f"drawtext=fontfile='{FONT_B}':text='V O X E L':fontcolor=white:fontsize=168:"
        f"x=(w-text_w)/2:y=(h-text_h)/2-70",
        f"drawtext=fontfile='{FONT_R}':text='LAUNCHER':fontcolor={ACCENT}:fontsize=52:"
        f"x=(w-text_w)/2:y=(h-text_h)/2+80",
        f"drawtext=fontfile='{FONT_R}':text='Minecraft Java Edition 启动器':fontcolor=0x9CB3A0:"
        f"fontsize=36:x=(w-text_w)/2:y=(h-text_h)/2+180",
        "fade=t=in:st=0:d=0.6",
        f"fade=t=out:st={seconds - 0.5:.2f}:d=0.5",
    ])
    run(["-f", "lavfi", "-i", f"color=c=0x0A0B0B:s={W}x{H}:r={FPS}:d={seconds}",
         "-vf", vf, "-frames:v", str(frames), "-c:v", "libx264", "-preset", "medium",
         "-crf", "18", out])


def end_card(seconds, out):
    frames = int(seconds * FPS)
    vf = ",".join([
        "format=yuv420p",
        f"drawtext=fontfile='{FONT_B}':text='VOXEL LAUNCHER':fontcolor=white:fontsize=96:"
        f"x=(w-text_w)/2:y=(h-text_h)/2-110",
        f"drawtext=fontfile='{FONT_R}':text='开源 · 免费 · 无需登录':fontcolor={ACCENT}:fontsize=44:"
        f"x=(w-text_w)/2:y=(h-text_h)/2+20",
        f"drawtext=fontfile='{FONT_R}':text='github.com/zhl2010/Voxel-MC-Launcher2':fontcolor=0x9CB3A0:"
        f"fontsize=34:x=(w-text_w)/2:y=(h-text_h)/2+110",
        "fade=t=in:st=0:d=0.5",
        f"fade=t=out:st={seconds - 0.6:.2f}:d=0.6",
    ])
    run(["-f", "lavfi", "-i", f"color=c=0x0A0B0B:s={W}x{H}:r={FPS}:d={seconds}",
         "-vf", vf, "-frames:v", str(frames), "-c:v", "libx264", "-preset", "medium",
         "-crf", "18", out])


segments = [
    ("01_title.mp4", lambda p: title_card(4.0, p)),
    ("02_home.mp4", lambda p: scene_image(os.path.join(RAW, "dk-home.png"), 5.5,
                                          "账号、内存、Java，启动器自己管", p, 1.0, 1.05)),
    ("03_download.mp4", lambda p: scene_image(os.path.join(RAW, "check3.png"), 5.5,
                                              "官方版本一键补齐，加载器按需安装", p, 1.06, 1.0)),
    ("04_installed.mp4", lambda p: scene_image(os.path.join(RAW, "inst4.png"), 5.5,
                                               "每个实例独立隔离，模组和存档互不干扰", p, 1.0, 1.05)),
    ("05_settings.mp4", lambda p: scene_image(os.path.join(RAW, "dk-settings.png"), 5.5,
                                              "PCL / HMCL 的隔离版本，放进来就能玩", p, 1.06, 1.0)),
    ("06_end.mp4", lambda p: end_card(4.0, p)),
]

paths = []
for name, build in segments:
    out = os.path.join(TMP, name)
    if not os.path.exists(out):
        print("building", name)
        build(out)
    paths.append(out)

listing = os.path.join(TMP, "list.txt")
with open(listing, "w", encoding="utf-8") as fh:
    for path in paths:
        fh.write("file '%s'\n" % path.replace("\\", "/"))

final = os.path.join(ROOT, "Voxel-Launcher-宣传片.mp4")
run(["-f", "concat", "-safe", "0", "-i", listing, "-c", "copy", final])
print("done", final, os.path.getsize(final))

