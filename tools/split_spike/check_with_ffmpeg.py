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
PACKET = 1024    # samples in one AAC packet
TOLERANCE = 2    # samples a click may be from its flash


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


def shown_at(path):
    """When each frame is shown, on the file's own clock."""
    out = run("ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "packet=pts_time", "-of", "json", str(path))
    return np.array(sorted(float(p["pts_time"]) for p in json.loads(out)["packets"]))


def sound(path, rate):
    """The sound placed on the file's own clock: sample 0 is time 0."""
    raw = run("ffmpeg", "-v", "error", "-i", str(path), "-vn", "-af", "aresample=async=1:first_pts=0",
              "-ac", "1", "-ar", str(rate), "-f", "f32le", "-")
    return np.frombuffer(raw, np.float32)


def packets(path):
    """What each stored sound packet hashes to, in order."""
    out = run("ffprobe", "-v", "error", "-select_streams", "a", "-show_packets", "-show_data_hash", "md5",
              "-show_entries", "packet=data_hash", "-of", "json", str(path))
    return [p["data_hash"] for p in json.loads(out)["packets"]]


def joins(folder):
    """How many recordings have a sound packet that none of their pieces holds."""
    failed = 0

    for whole in sorted(folder.glob("*-whole.mp4")):
        source = packets(whole)
        reached = 0
        ok = True
        spans = []

        for piece in sorted(folder.glob(whole.name.replace("-whole.mp4", "-piece*.mp4"))):
            part = packets(piece)
            # The latest place it fits without leaving a gap, or the first place it fits at all.
            places = [i for i in range(len(source) - len(part) + 1) if source[i:i + len(part)] == part]
            at = max((i for i in places if i <= reached), default=places[0] if places else -1)
            ok = ok and bool(part) and 0 <= at <= reached
            reached = at + len(part)
            spans.append((at, reached - 1))

        if not spans:
            continue

        ok = ok and reached == len(source)
        failed += not ok
        print(f"{'PASS' if ok else 'FAIL'}  {whole.name:24} sound packets {spans} of {len(source)}")

    return failed


def main():
    folder = Path(sys.argv[1])
    paths = sorted(folder.glob("*.mp4"))
    failed = 0

    if not paths:
        print(f"no mp4s in {folder}")
        return 2

    for path in paths:
        info = streams(path)
        video, audio = info["video"], info["audio"]
        rate = int(audio["sample_rate"])
        numbers, flashes = frames(path, int(video["width"]), int(video["height"]))
        pcm = sound(path, rate)
        times = shown_at(path)
        on_time = len(times) == len(numbers) and bool(np.all(np.abs(times - np.arange(len(times)) / FPS) < 0.001))

        in_order = bool(np.all(np.diff(numbers) == 1))
        flashes_right = all(bool(f) == (int(n) in EVENTS) for n, f in zip(numbers, flashes))
        offsets = []
        early = 0
        opens = float(audio.get("start_time", 0.0))

        for index in np.flatnonzero(flashes[:len(times)]):
            # When it is really shown, not when it should be: the picture can be the late one.
            flash = times[index]

            # A piece's sound is full one packet after it opens. split_spike checks that this is
            # before the cut, so a flash shown earlier than that belongs to the piece before.
            if opens > 0 and flash < opens + PACKET / rate:
                early += 1
                continue

            centre = int(flash * rate)
            reach = int(0.08 * rate)
            lo = max(0, centre - reach)
            window = pcm[lo:centre + reach]
            peak = int(np.argmax(window)) if len(window) else 0
            offsets.append(float((lo + peak) / rate - flash) if len(window) and window[peak] > 0.4 else float("nan"))

        # Every one of them, asked for by name: a nan compares as neither better nor worse.
        together = bool(offsets) and all(np.isfinite(o) and abs(o) * rate <= TOLERANCE + 0.01 for o in offsets)
        ok = in_order and on_time and flashes_right and together
        failed += not ok
        print(f"{'PASS' if ok else 'FAIL'}  {path.name:24} frames {numbers[0]}-{numbers[-1]} ({len(numbers)})"
              f"  in order {in_order}  on time {on_time}  flashes {flashes_right}"
              f"  click-flash samples {[round(o * rate, 1) for o in offsets]}, {early} before the sound opens"
              f"  starts v {video.get('start_time')} a {audio.get('start_time')}"
              f"  priming {audio.get('initial_padding', '?')}  B {video.get('has_b_frames')}")

    failed += joins(folder)
    print("ALL PASSED" if failed == 0 else f"{failed} FAILED")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
