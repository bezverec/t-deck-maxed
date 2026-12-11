"""Package the PlatformIO build for LILYGO Spark and GitHub Releases."""

import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def partition_entries(table):
    entries = {}
    for record in struct.iter_unpack("<HBBLL16sL", table):
        magic, _, _, offset, size, name, _ = record
        if magic != 0x50AA:
            break
        entries[name.rstrip(b"\0")] = (offset, size)
    return entries


def package(version, project, core, destination):
    source = (project / "src/main.cpp").read_text(encoding="utf-8")
    declared = re.search(r'constexpr char FirmwareVersion\[\] = "(v[0-9.]+)";', source)
    if not declared or declared[1] != version:
        raise ValueError(f"{version} does not match FirmwareVersion in src/main.cpp")

    build = project / ".pio/build/t-deck-max"
    firmware = build / "firmware.bin"
    app = firmware.read_bytes()
    if not app.startswith(b"\xE9") or version.encode() + b"\0" not in app:
        raise ValueError("firmware.bin does not contain the requested ESP32 firmware version")

    partitions = partition_entries((build / "partitions.bin").read_bytes())
    if partitions.get(b"nvs") != (0x9000, 0x5000) or partitions.get(b"otadata") != (0xE000, 0x2000):
        raise ValueError("Review release offsets before packaging this partition table")
    app_start, app_size = partitions.get(b"app0", (0, 0))
    if app_start != 0x10000 or len(app) > app_size:
        raise ValueError("Application does not fit the expected app0 partition at 0x10000")

    packages = core / "packages"
    esptool = packages / "tool-esptoolpy/esptool.py"
    ota_init = packages / "framework-arduinoespressif32/tools/partitions/boot_app0.bin"
    prefix = f"t-deck-maxed-{version}"
    destination.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination) as temporary:
        staging = Path(temporary)
        install = staging / f"{prefix}-install.bin"
        update = staging / f"{prefix}-update.bin"
        shutil.copyfile(firmware, update)
        subprocess.run(
            [
                sys.executable, str(esptool), "--chip", "esp32s3", "merge_bin",
                "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB",
                "-o", str(install), "0x0", str(build / "bootloader.bin"),
                "0x8000", str(build / "partitions.bin"), "0xe000", str(ota_init),
                "0x10000", str(update),
            ],
            check=True,
        )
        merged = install.read_bytes()
        if merged[0x9000:0xE000] != b"\xFF" * 0x5000 or merged[app_start:] != app:
            raise ValueError("Merged image has an unexpected settings area or application")
        sums = staging / "SHA256SUMS.txt"
        sums.write_text(
            "".join(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n"
                    for path in (install, update)),
            encoding="ascii",
            newline="\n",
        )
        for path in (install, update, sums):
            path.replace(destination / path.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="Firmware version tag, for example v00.53.00")
    parser.add_argument("--project", type=Path, default=Path.cwd())
    parser.add_argument("--output-dir", type=Path)
    args = parser.parse_args()
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", args.version):
        parser.error("version must use the form v00.53.00")

    project = args.project.resolve()
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", "~/.platformio")).expanduser().resolve()
    destination = args.output_dir or project / ".pio/release" / args.version
    try:
        package(args.version, project, core, destination.resolve())
    except (OSError, ValueError, struct.error, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Could not package release: {error}\n")
    print(f"Release assets written to {destination}")


if __name__ == "__main__":
    main()
