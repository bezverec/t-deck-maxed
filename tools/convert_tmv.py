"""Convert a local video to a T-Deck MAXed TMV stream with FFmpeg."""

import argparse
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path


HEADER = struct.Struct("<4sHHII")
RATE = 16000
MAX_SECONDS = 43200
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))


def pack_frame(gray, width, dither):
    """Pack black pixels MSB first. Keep the threshold grid fixed between frames."""
    out = bytearray(len(gray) // 8)
    for i, pixel in enumerate(gray):
        threshold = 8 + BAYER[(i // width) % 4][i % 4] * 16 if dither else 128
        if pixel < threshold:
            out[i // 8] |= 128 >> (i % 8)
    return out


def convert(source, output, portrait=False, silent=False, dither=True, fps=1):
    if fps not in (1, 2):
        raise ValueError("TMV supports 1 or 2 fps.")
    source = source.resolve(strict=True)
    if not source.is_file() or output.suffix.lower() != ".tmv":
        raise ValueError("Choose a local video file and a .tmv output path.")
    if output.exists():
        raise FileExistsError(f"Output already exists: {output}")
    width, height = (240, 320) if portrait else (320, 240)
    audio = False
    inputs = ["-protocol_whitelist", "file", "-i", str(source)]
    if not silent:
        info = subprocess.check_output([
            "ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries",
            "stream=index", "-of", "json", *inputs,
        ])
        audio = bool(json.loads(info)["streams"])
    pcm_bytes = RATE * 2 // fps if audio else 0
    max_frames = min(MAX_SECONDS * fps, (0x7fffffff - HEADER.size) // (9600 + pcm_bytes))
    ffmpeg = ["ffmpeg", "-nostdin", "-v", "error", "-xerror", *inputs]
    with tempfile.TemporaryDirectory(dir=output.parent) as directory:
        pcm = Path(directory) / "audio.pcm"
        if audio:
            subprocess.run([*ffmpeg, "-map", "0:a:0", "-ac", "1", "-ar", str(RATE),
                            "-af", "aresample=async=1:first_pts=0", "-t", str(MAX_SECONDS),
                            "-f", "s16le", str(pcm)], check=True)
        else:
            pcm.touch()
        filters = (f"fps={fps}:start_time=0:round=up:eof_action=pass,"
                   f"scale={width}:{height}:force_original_aspect_ratio=decrease:reset_sar=1,"
                   f"pad={width}:{height}:(ow-iw)/2:(oh-ih)/2:white,format=gray")
        command = [*ffmpeg, "-map", "0:V:0", "-vf", filters, "-f", "rawvideo", "pipe:1"]
        tmp = Path(directory) / "out.tmv"
        with tmp.open("wb") as stream, pcm.open("rb") as track:
            stream.write(bytes(HEADER.size))
            count = 0
            with subprocess.Popen(command, stdout=subprocess.PIPE) as process:
                try:
                    while True:
                        frame = process.stdout.read(width * height)
                        if not frame:
                            break
                        if len(frame) != width * height or count >= max_frames:
                            raise ValueError("Incomplete frame or video exceeds 12 hours or 2 GiB.")
                        stream.write(pack_frame(frame, width, dither))
                        if audio:
                            stream.write(track.read(pcm_bytes).ljust(pcm_bytes, b"\0"))
                        count += 1
                finally:
                    if process.poll() is None and not process.stdout.closed:
                        process.stdout.close()
                if process.wait() or not count:
                    raise ValueError("FFmpeg could not decode the video.")
            stream.seek(0)
            stream.write(HEADER.pack(b"TMV1" if fps == 1 else b"TMV2", width, height, count, RATE if audio else 0))
        with output.open("xb") as dest:
            with tmp.open("rb") as src:
                shutil.copyfileobj(src, dest)
    return count / fps


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--fps", type=int, choices=(1, 2), default=1,
                        help="1 (default) or experimental 2 fps for firmware v00.56.00 and later")
    parser.add_argument("--portrait", action="store_true", help="240x320 instead of 320x240")
    parser.add_argument("--silent", action="store_true", help="Omit audio")
    parser.add_argument("--threshold", action="store_true", help="Disable ordered dithering")
    args = parser.parse_args()
    try:
        seconds = convert(args.source, args.output, args.portrait, args.silent, not args.threshold, args.fps)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Conversion failed: {error}\n")
    print(f"{args.output} | {seconds:g} s | {args.fps} fps | {args.output.stat().st_size} bytes")


if __name__ == "__main__":
    main()
