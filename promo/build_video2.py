import os
import subprocess
import sys
import imageio_ffmpeg

FF = imageio_ffmpeg.get_ffmpeg_exe()
ROOT = os.path.dirname(os.path.abspath(__file__))
RAW = os.path.join(ROOT, "raw")
SEG = os.path.join(ROOT, "_seg")
FONT_B = "C\\:/Windows/Fonts/msyhbd.ttc"

W, H = 1920, 1080
SCREEN_H = 1012          # 录屏缩放后的高度，下面留 68px 给字幕
FPS = 30


def run(args):
    proc = subprocess.run([FF, "-y", "-hide_banner", "-loglevel", "error"] + args,
                          capture_output=True, text=True)
    if proc.returncode != 0:
        print(proc.stderr[-3000:])
        sys.exit(1)


captions = [
    (0.0, 7.6, "模组、资源包、光影，点一下就装"),
    (7.6, 13.4, "官方版本一键补齐，加载器按需安装"),
    (13.4, 16.6, "每个实例独立隔离，模组和存档互不干扰"),
    (16.6, 30.0, "账号、内存、Java，启动器自己管"),
]

filters = [
    f"fps={FPS}",
    f"scale={W}:{SCREEN_H}:flags=lanczos",
    f"pad={W}:{H}:0:0:color=0x0A0B0B",
]
for start, end, text in captions:
    filters.append(
        f"drawtext=fontfile='{FONT_B}':text='{text}':fontcolor=white:fontsize=46:"
        f"x=(w-text_w)/2:y={H - 62}:enable='between(t,{start},{end})'"
    )
filters.append("format=yuv420p")

out = os.path.join(SEG, "10_screen.mp4")
run(["-framerate", "15", "-i", os.path.join(RAW, "frames", "f%04d.jpg"),
     "-vf", ",".join(filters), "-r", str(FPS),
     "-c:v", "libx264", "-preset", "medium", "-crf", "19", out])

parts = [os.path.join(SEG, "01_title.mp4"), out, os.path.join(SEG, "06_end.mp4")]
listing = os.path.join(SEG, "list2.txt")
with open(listing, "w", encoding="utf-8") as fh:
    for path in parts:
        fh.write("file '%s'\n" % path.replace("\\", "/"))

silent = os.path.join(RAW, "silent.mp4")
run(["-f", "concat", "-safe", "0", "-i", listing, "-c", "copy", silent])

bgm = os.path.join(ROOT, "bgm.wav")
final = os.path.join(ROOT, "Voxel-Launcher-宣传片.mp4")
run(["-i", silent, "-i", bgm, "-filter_complex",
     "[1:a]atrim=0:30,apad,atrim=0:30,afade=t=in:st=0:d=1.0,"
     "afade=t=out:st=27.4:d=2.6,volume=0.85[a]",
     "-map", "0:v", "-map", "[a]", "-c:v", "copy", "-c:a", "aac", "-b:a", "192k",
     "-shortest", final])
print("done", final, os.path.getsize(final))