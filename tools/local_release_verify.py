#!/usr/bin/env python3
"""Build an immutable desktop candidate without publishing or changing any refs."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

if __package__:
    from . import check_version_consistency
else:
    import check_version_consistency

ROOT = Path(__file__).resolve().parents[1]
CLIENT = ROOT / "electron-client"
TARGETS = {"win": ("nsis",), "linux": ("AppImage",), "mac": ("dmg", "zip")}
PACKS = ["manifest_3d.json", "textures_3d.pack", "ants_3d.pack", "items_3d.pack", "terrain_3d.pack"]


def run(*args, cwd=ROOT, **kwargs):
    subprocess.run(args, check=True, cwd=cwd, **kwargs)


def sums(folder):
    lines = []
    for path in sorted(folder.iterdir(), key=lambda p: p.name.encode()):
        if path.name == "SHA256SUMS":
            continue
        digest = hashlib.sha256()
        with path.open("rb") as source:
            for chunk in iter(lambda: source.read(1024 * 1024), b""):
                digest.update(chunk)
        lines.append(f"{digest.hexdigest()}  {path.name}\n")
    if not lines:
        raise ValueError("No artifacts")
    return "".join(lines).encode()


def verify(folder):
    if (folder / "SHA256SUMS").read_bytes() != sums(folder):
        raise ValueError("SHA256SUMS mismatch")


def require(path):
    if not path.is_file() or not path.stat().st_size:
        raise ValueError(f"Missing or empty {path}")
    return path


def smoke(platform, version, sha):
    dist = CLIENT / "dist"
    if platform == "win":
        resources = dist / "win-unpacked/resources"
        installer = require(dist / f"Ants-and-Uncles-Setup-{version}.exe")
        run("7z", "t", installer)
        for dll in ("SDL2.dll", "SDL2_ttf.dll"):
            require(resources / "bin" / dll)
        assets = [installer, dist / "latest.yml"]
    elif platform == "linux":
        image, = dist.glob("*.AppImage")
        run(image, "--appimage-extract", cwd=dist, stdout=subprocess.DEVNULL)
        resources = dist / "squashfs-root/resources"
        assets = [image, dist / "latest-linux.yml"]
    else:
        resources, = dist.glob("mac*/*.app/Contents/Resources")
        dmg, = dist.glob("*.dmg")
        archive, = dist.glob("*.zip")
        run("hdiutil", "verify", dmg)
        with zipfile.ZipFile(archive) as bundle:
            if bundle.testzip() or not any(n.endswith("/Resources/bin/ants") for n in bundle.namelist()):
                raise ValueError("Invalid macOS ZIP")
        assets = [dmg, archive, dist / "latest-mac.yml"]

    metadata = require(assets[-1]).read_text(encoding="utf-8")
    if f"version: {version}" not in metadata.splitlines():
        raise ValueError("Updater metadata version mismatch")
    models = resources / "assets/models_3d"
    for name in PACKS:
        require(models / name)
    if any(models.glob("*.gz")):
        raise ValueError("Compressed model packs in desktop resources")
    native = resources / "bin" / ("ants.exe" if platform == "win" else "ants")
    info = subprocess.check_output([require(native), "--version"], text=True, timeout=30)
    if f"ants v{version} build {sha} " not in info:
        raise ValueError(f"Unexpected packaged build: {info}")
    return assets + list(dist.glob("*.blockmap"))


def build(platform, sha, number):
    problems = check_version_consistency.check(ROOT)
    if problems:
        raise ValueError("\n".join(problems))
    version = (ROOT / "VERSION").read_text().strip()
    os.environ.update(ANTS_BUILD_ID=sha, ANTS_BUILD_NUMBER=number, CSC_IDENTITY_AUTO_DISCOVERY="false",
                      SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    run("node", "--test", "tests/updater_fallback.test.js", cwd=CLIENT)
    npm = "npm.cmd" if platform == "win" else "npm"
    run(npm, "ci", cwd=CLIENT)
    run(npm, "test", cwd=CLIENT)
    flags = {
        "win": ["-DCMAKE_CXX_COMPILER=cl", "-DCMAKE_C_COMPILER=cl", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded"],
        "linux": ["-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc"],
        "mac": ["-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64", "-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0"],
    }
    run("cmake", "-S", ".", "-B", "build", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        "-DANTS_RELEASE_BUILD=ON", "-DBUILD_TESTS=OFF", "-DANTS_BUILD_TOOLS=OFF",
        f"-DANTS_BUILD_ID={sha}", *flags[platform])
    run("cmake", "--build", "build", "--target", "ants")
    if platform == "win":
        app = ROOT / "build/src/ants_app"
        (app / "Release").mkdir(exist_ok=True)
        for name in ("ants.exe", "SDL2.dll", "SDL2_ttf.dll"):
            shutil.copy2(app / name, app / "Release")
    run(sys.executable, "-m", "tools.ant_models.build_game_pack", "--out", "assets/models_3d")
    run(npm, "run", "dist", "--", "--" + platform, *TARGETS[platform], "--publish", "never", cwd=CLIENT)
    out = ROOT / "verified"
    out.mkdir()
    for asset in smoke(platform, version, sha):
        shutil.copy2(require(asset), out)
    (out / "SHA256SUMS").write_bytes(sums(out))
    verify(out)


def remote(command, platform, sha, number, source, scratch):
    # Keep stdout exclusively for the binary return stream, including over SSH.
    script = f"""set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
tar xf -
python3 tools/local_release_verify.py --worker {platform} {sha} {number} >&2
COPYFILE_DISABLE=1 tar cf - -C verified ."""
    if platform == "mac":
        args = [*command, "sh -c " + shlex.quote(script)]
    else:
        args = [*command, "sh", "-c", script]
    result = scratch / (platform + ".tar")
    with source.open("rb") as data, result.open("wb") as output:
        run(*args, stdin=data, stdout=output)
    folder = scratch / platform
    folder.mkdir()
    with tarfile.open(result) as archive:
        for item in archive:
            if item.isdir():
                continue
            name = Path(item.name).name
            if not item.isfile() or not re.fullmatch(r"[\w .&()+-]+", name) or name in (".", ".."):
                raise ValueError("Unexpected artifact name or type")
            with (folder / name).open("xb") as dest:
                shutil.copyfileobj(archive.extractfile(item), dest)
    verify(folder)
    return folder


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--linux-mode", choices=("wsl", "docker"))
    parser.add_argument("--docker-image", default=os.getenv("ANTS_LINUX_BUILD_IMAGE"))
    parser.add_argument("--mac-host", default=os.getenv("ANTS_MAC_BUILD_HOST"))
    parser.add_argument("--output", type=Path)
    parser.add_argument("--worker", nargs=3, help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if args.worker:
        return build(*args.worker)
    problems = check_version_consistency.check(ROOT)
    if problems:
        raise ValueError("\n".join(problems))
    sha = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    number = subprocess.check_output(["git", "rev-list", "--count", sha], cwd=ROOT, text=True).strip()
    jobs = {}
    if args.linux_mode == "docker":
        if not args.docker_image or args.docker_image.startswith("-"):
            parser.error("Docker requires --docker-image or ANTS_LINUX_BUILD_IMAGE")
        jobs["linux"] = ["docker", "run", "--rm", "-i", args.docker_image]
    elif args.linux_mode:
        jobs["linux"] = ["wsl", "--exec"]
    if args.mac_host:
        if not re.fullmatch(r"[\w][\w.@-]*", args.mac_host):
            parser.error("Use an SSH alias or a host with optional user")
        jobs["mac"] = ["ssh", "-T", "-o", "BatchMode=yes", args.mac_host]
    output = (args.output or ROOT / "dist" / sha).resolve()
    print(f"Candidate {sha} -> {output}")
    for platform in ["win", *jobs]:
        print(platform, "updater_fallback.test.js, npm test, native Release,", *TARGETS[platform], "smoke")
    print("Generate and verify SHA256SUMS", flush=True)
    if len(jobs) != 2:
        print("Partial platform selection. Do not promote this build.", flush=True)
    if args.dry_run:
        return
    if sys.platform != "win32":
        parser.error("Run from an x64 Windows developer shell")
    if output.exists():
        parser.error("Choose a fresh output directory")
    run("git", "diff", "--exit-code", "--quiet", sha, "--")
    with tempfile.TemporaryDirectory() as tmp:
        scratch = Path(tmp)
        source = scratch / "source.tar"
        run("git", "archive", "--format=tar", "-o", source, sha)
        win = scratch / "win"
        win.mkdir()
        run("tar", "xf", source, cwd=win)
        run(sys.executable, "tools/local_release_verify.py", "--worker", "win", sha, number, cwd=win)
        folders = [win / "verified"]
        verify(folders[0])
        for platform, command in jobs.items():
            folders.append(remote(command, platform, sha, number, source, scratch))
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=output.parent) as staging:
            combined = Path(staging) / "combined"
            combined.mkdir()
            for folder in folders:
                for asset in folder.iterdir():
                    if asset.name == "SHA256SUMS":
                        continue
                    if (combined / asset.name).exists():
                        raise ValueError(f"Duplicate asset {asset.name}")
                    shutil.copy2(asset, combined)
            (combined / "SHA256SUMS").write_bytes(sums(combined))
            verify(combined)
            combined.rename(output)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError, tarfile.TarError, zipfile.BadZipFile) as error:
        sys.exit(f"Release verification failed: {error}")
