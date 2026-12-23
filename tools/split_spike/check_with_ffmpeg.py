"""A second opinion on what split_spike wrote, from decoders that are not Windows'.

split_spike reads its files back with Media Foundation, which also wrote them, so a mistake the
two halves share would not show. This decodes the same files with ffmpeg. ffmpeg is only used to
check the spike: Quarry does not use it to split.

    python check_with_ffmpeg.py <folder split_spike wrote to>

Needs ffmpeg and ffprobe on PATH, and numpy.
"""

import json
import subprocess
import sys
from pathlib import Path

import numpy as np

FPS = 60
EVENTS = {45, 200, 274, 290, 400, 545, 600, 800}


def run(*args):
    return subprocess.run(args, check=True, capture_output=True).stdout


def streams(path):
    out = run("ffprobe", "-v", "error", "-of", "json", "-show_streams", str(path))
    return {s["codec_type"]: s for s in json.loads(out)["streams"]}


def frames(path, width, height):
    """(number, flash) of every decoded frame, read from the bar code and the flash square."""
    cell = width // 16
    # Only the two strips that carry information, stacked, so little is piped.
    graph = (f"[0:v]split[a][b];[a]crop={width}:2:0:24[x];"
             f"[b]crop={width}:2:0:{height - 80}[y];[x][y]vstack,format=gray")
    raw = run("ffmpeg", "-v", "error", "-threads", "4", "-i", str(path), "-filter_complex", graph,
              "-fps_mode", "passthrough", "-f", "rawvideo", "-")
    rows = np.frombuffer(raw, np.uint8).reshape(-1, 4, width)
    bits = rows[:, 0, cell // 2::cell][:, :16] > 128
    return (bits * (1 << np.arange(16))).sum(axis=1), rows[:, 2, 80] > 128


def sound(path, rate):
    """The sound placed on the file's own clock: sample 0 is time 0."""
    raw = run("ffmpeg", "-v", "error", "-i", str(path), "-vn", "-af", "aresample=async=1:first_pts=0",
              "-ac", "1", "-ar", str(rate), "-f", "f32le", "-")
    return np.frombuffer(raw, np.float32)


def main():
    folder = Path(sys.argv[1])
    failed = 0

    for path in sorted(folder.glob("*.mp4")):
        info = streams(path)
        video, audio = info["video"], info["audio"]
        rate = int(audio["sample_rate"])
        numbers, flashes = frames(path, int(video["width"]), int(video["height"]))
        pcm = sound(path, rate)

        in_order = bool(np.all(np.diff(numbers) == 1))
        flashes_right = all(bool(f) == (int(n) in EVENTS) for n, f in zip(numbers, flashes))
        offsets = []

        for index in np.flatnonzero(flashes):
            centre = int(index / FPS * rate)
            reach = int(0.08 * rate)
            lo = max(0, centre - reach)
            window = pcm[lo:centre + reach]
            peak = int(np.argmax(window)) if len(window) else 0
            offsets.append(float((lo + peak) / rate - index / FPS) if len(window) and window[peak] > 0.4 else float("nan"))

        worst = max((abs(o) for o in offsets), default=float("nan"))
        ok = in_order and flashes_right and worst <= 1 / FPS
        failed += not ok
        print(f"{'PASS' if ok else 'FAIL'}  {path.name:24} frames {numbers[0]}-{numbers[-1]} ({len(numbers)})"
              f"  in order {in_order}  flashes {flashes_right}"
              f"  click-flash ms {[round(o * 1000, 1) for o in offsets]}"
              f"  starts v {video.get('start_time')} a {audio.get('start_time')}"
              f"  priming {audio.get('initial_padding', '?')}  B {video.get('has_b_frames')}")

    print("ALL PASSED" if failed == 0 else f"{failed} FAILED")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
