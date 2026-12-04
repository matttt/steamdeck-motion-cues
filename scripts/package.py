#!/usr/bin/env python3
"""Create an installable Decky ZIP from the frontend and Linux renderer."""

import hashlib
import json
from pathlib import Path
import struct
import zipfile


ROOT = Path(__file__).resolve().parent.parent


def digest(file: Path) -> str:
    return hashlib.sha256(file.read_bytes()).hexdigest()


def package():
    version = json.loads((ROOT / "package.json").read_text())["version"]
    plugin_name = json.loads((ROOT / "plugin.json").read_text())["name"]
    binary = ROOT / "bin" / "SteamDeckMotionCues"
    files = [ROOT / name for name in (
        "plugin.json", "package.json", "main.py", "LICENSE", "README.md",
        "THIRD_PARTY_NOTICES.md", "dist/index.js", "reshade/MotionCues.fx",
    )]
    files.append(binary)
    for file in files:
        if not file.is_file() or file.is_symlink():
            raise RuntimeError(f"Missing release file or unexpected symlink: {file}")

    with binary.open("rb") as renderer:
        header = renderer.read(20)
    if len(header) < 20 or header[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", header, 18)[0] != 62:
        raise RuntimeError(f"Expected Linux x86-64 binary: {binary.name}")

    output = ROOT / "release"
    output.mkdir(exist_ok=True)
    archive = output / f"SteamDeckMotionCues-{version}.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as zip_file:
        for file in files:
            info = zipfile.ZipInfo(f"{plugin_name}/{file.relative_to(ROOT).as_posix()}")
            info.create_system = 3
            mode = 0o755 if file == binary else 0o644
            info.external_attr = (0o100000 | mode) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            zip_file.writestr(info, file.read_bytes())
    checksum = f"{digest(archive)}  {archive.name}\n"
    archive.with_suffix(".zip.sha256").write_text(checksum)
    print(f"Created {archive} ({archive.stat().st_size:,} bytes)")
    print(checksum, end="")


if __name__ == "__main__":
    package()
