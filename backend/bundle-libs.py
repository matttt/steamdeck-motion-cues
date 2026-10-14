#!/usr/bin/env python3
"""Bundle Linux renderer dependencies, leaving the C runtime and GPU stack to SteamOS."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


SYSTEM_LIBRARIES = {
    "libc.so.6", "libm.so.6", "libdl.so.2", "libpthread.so.0", "librt.so.1",
    "libresolv.so.2", "libutil.so.1", "libstdc++.so.6", "libgcc_s.so.1",
    "libGL.so.1", "libOpenGL.so.0", "libGLX.so.0", "libGLdispatch.so.0", "libEGL.so.1",
}
# GLFW also loads X11 extensions at runtime, which may not appear in ldd output.
EXTRA_LIBRARIES = (
    "libglfw.so.3", "libGLU.so.1", "libXcursor.so.1", "libXrandr.so.2",
    "libXi.so.6", "libXinerama.so.1", "libXxf86vm.so.1",
)


def dependencies(binary: Path) -> dict[str, Path]:
    env = {**os.environ, "LC_ALL": "C"}
    env.pop("LD_LIBRARY_PATH", None)
    result = subprocess.run(["ldd", str(binary)], env=env, text=True, capture_output=True, check=True)
    libraries = {}
    for line in result.stdout.splitlines():
        if "=>" not in line:
            continue
        name, location = line.split("=>", 1)
        name = name.strip()
        if "not found" in location:
            raise RuntimeError(f"Missing dependency {name} required by {binary}")
        libraries[name] = Path(location.strip().split()[0])
    return libraries


def copy_license(name: str, library: Path, destination: Path) -> dict[str, str]:
    if shutil.which("dpkg-query"):
        candidates = [library, library.resolve(), Path("/usr") / library.relative_to("/")]
        for candidate in candidates:
            query = subprocess.run(["dpkg-query", "-S", str(candidate)], text=True, capture_output=True)
            if query.returncode == 0:
                package = query.stdout.split(": ", 1)[0]
                package_name = package.split(":", 1)[0]
                license_file = Path("/usr/share/doc") / package_name / "copyright"
                if not license_file.is_file():
                    continue
                text = license_file.read_text()
                shutil.copyfile(license_file, destination / f"{name}.txt")
                for common_name in re.findall(r"/usr/share/common-licenses/([\w.+-]+)", text):
                    common_license = Path("/usr/share/common-licenses") / common_name
                    if common_license.is_file():
                        shutil.copyfile(common_license, destination / common_name)
                version = subprocess.check_output(
                    ["dpkg-query", "-W", "-f=${Version}", package], text=True
                ).strip()
                return {"package": package, "version": version}
    elif shutil.which("pacman"):
        package = subprocess.check_output(["pacman", "-Qoq", str(library)], text=True).strip()
        license_dir = Path("/usr/share/licenses") / package
        files = [file for file in license_dir.rglob("*") if file.is_file()]
        if files:
            for index, file in enumerate(files):
                shutil.copyfile(file, destination / f"{name}-{index}.txt")
            return {"package": package, "version": subprocess.check_output(
                ["pacman", "-Q", package], text=True
            ).strip()}
    raise RuntimeError(f"Cannot find distribution copyright notices for {library}; use the Docker build")


def digest(file: Path) -> str:
    return hashlib.sha256(file.read_bytes()).hexdigest()


def bundle(binary: Path):
    if sys.platform != "linux" or binary.read_bytes()[:4] != b"\x7fELF":
        raise RuntimeError("Build and bundle the renderer on Linux, or use pnpm build:backend:docker")
    if not shutil.which("patchelf"):
        raise RuntimeError("patchelf is required to make the bundled libraries relocatable")

    destination = binary.parent
    # This directory contains generated output only. Never resolve against stale libraries.
    for old_library in destination.glob("*.so*"):
        old_library.unlink()
    license_dir = destination / "licenses"
    if license_dir.exists():
        shutil.rmtree(license_dir)
    license_dir.mkdir()
    (destination / "libraries.json").unlink(missing_ok=True)

    libraries = dependencies(binary)
    cache = subprocess.check_output(["ldconfig", "-p"], text=True)
    for name in EXTRA_LIBRARIES:
        match = re.search(rf"^\s*{re.escape(name)}\s+\([^\n]*x86-64[^\n]*\) => (\S+)", cache, re.MULTILINE)
        if not match:
            raise RuntimeError(f"Install {name} in the build environment before bundling")
        library = Path(match.group(1))
        libraries[name] = library
        libraries.update(dependencies(library))

    manifest = {"binary": {"name": binary.name, "sha256": digest(binary)}, "libraries": []}
    for name, library in sorted(libraries.items()):
        if name in SYSTEM_LIBRARIES:
            continue
        target = destination / name
        package = copy_license(name, library, license_dir)
        shutil.copyfile(library, target)
        target.chmod(0o644)
        # RUNPATH must be set on each library to cover transitive dependencies too.
        subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", str(target)], check=True)
        manifest["libraries"].append({"name": name, "sha256": digest(target), **package})
        print(f"Bundled {name} ({package['package']})")
    (destination / "libraries.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    bundle(Path(sys.argv[1]).resolve())
