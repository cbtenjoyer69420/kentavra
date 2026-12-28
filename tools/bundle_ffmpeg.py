"""Install only the standalone Windows encoder and its accompanying notices."""
import argparse
import hashlib
from pathlib import Path
import shutil
import tempfile
import urllib.request
import zipfile

VERSION = "9.1"
PACKAGE = f"ffmpeg-{VERSION}-essentials_build"
URL = f"https://github.com/GyanD/codexffmpeg/releases/download/{VERSION}/{PACKAGE}.zip"
SHA256 = "b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd"


def check(path):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(block)
    if digest.hexdigest() != SHA256:
        raise SystemExit(f"FFmpeg archive failed SHA-256 verification: {path}")


def install(build):
    cache = build / "ffmpeg-cache"
    cache.mkdir(parents=True, exist_ok=True)
    archive = cache / (PACKAGE + ".zip")
    if not archive.exists():
        print(f"Downloading {URL}", flush=True)
        with tempfile.TemporaryDirectory(dir=cache) as scratch:
            part = Path(scratch) / archive.name
            with urllib.request.urlopen(URL, timeout=120) as src, part.open("wb") as dst:
                shutil.copyfileobj(src, dst, 1024 * 1024)
            check(part)
            part.replace(archive)
    else:
        check(archive)

    folder = build / "FFmpeg"
    folder.mkdir(exist_ok=True)
    with zipfile.ZipFile(archive) as z, tempfile.TemporaryDirectory(dir=folder) as scratch:
        for item in ("LICENSE", "README.txt", "bin/ffmpeg.exe"):
            file = Path(scratch) / Path(item).name
            with z.open(f"{PACKAGE}/{item}") as src, file.open("wb") as dst:
                shutil.copyfileobj(src, dst, 1024 * 1024)
            file.replace(folder / file.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="directory containing tnfree.exe")
    install(parser.parse_args().build)
