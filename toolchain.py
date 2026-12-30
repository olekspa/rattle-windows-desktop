"""Acquire the public Windows compiler. Verify the archive and every extracted file."""
import hashlib
import os
from pathlib import Path
import shutil
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parent
CACHE = ROOT / ".tools"
VERSION = "v0.1.0-preview.1"
ZIP = f"Rattle-Windows-x64-{VERSION}.zip"
URL = f"https://github.com/olekspa/rattle-windows-compiler/releases/download/{VERSION}/{ZIP}"
ARCHIVE_SHA = "88e0e10a68ed05d95655baf5d0835b70a345d5e27f168d49a8d77be9abff5c4b"
MANIFEST_SHA = "4b46537a8c44e2b4b82988ebd85efdd36bfa39d75d5bb0dbd747da37463bb72e"
KIT = CACHE / VERSION / "windows-x64"


def verify(path, expected):
    with path.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != expected:
            raise ValueError(f"SHA-256 mismatch for {path}. Replace it with a clean copy.")


def verify_kit(folder):
    manifest = folder / "SHA256SUMS"
    verify(manifest, MANIFEST_SHA)
    entries = {"SHA256SUMS"}
    for row in manifest.read_text(encoding="utf-8").splitlines():
        digest, name = row.split("  ", 1)
        verify(folder / name, digest)
        entries.add(name)
    found = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()}
    if entries != found:
        raise ValueError(f"Unexpected compiler files in {folder}: {found ^ entries}")


def ensure_kit():
    if KIT.exists():
        verify_kit(KIT)
        return KIT
    CACHE.mkdir(exist_ok=True)
    archive = CACHE / ZIP
    with tempfile.TemporaryDirectory(dir=CACHE) as temp:
        stage = Path(temp)
        if not archive.exists():
            print(f"Downloading {URL}", flush=True)
            with urllib.request.urlopen(URL, timeout=90) as response, (stage / ZIP).open("wb") as out:
                shutil.copyfileobj(response, out)
            verify(stage / ZIP, ARCHIVE_SHA)
            os.replace(stage / ZIP, archive)
        verify(archive, ARCHIVE_SHA)
        with zipfile.ZipFile(archive) as z:
            z.extractall(stage / "unpacked")
        verify_kit(stage / "unpacked/windows-x64")
        (stage / "unpacked").rename(KIT.parent)
    return KIT


if __name__ == "__main__":
    print(ensure_kit())
