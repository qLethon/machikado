"""Inspect a Windows distribution before uploading it. Report filenames, never matching data."""
import argparse
import os
from pathlib import Path, PurePosixPath
import re
import sys
import zipfile


SECRETS = (
    re.compile(rb"(?im)^\s*SecurityToken\s*=\s*[0-9a-f]{32}\s*$"),
    re.compile(rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----[\r\n]+[A-Za-z0-9+/=]{32,}"),
    re.compile(rb"\bgh[pousr]_[A-Za-z0-9]{36,255}\b|\bgithub_pat_[A-Za-z0-9_]{64,255}\b"),
    re.compile(rb"\bxox[bpa]-[A-Za-z0-9-]{32,255}\b"),
)
PRIVATE_FOLDERS = {"saved", "intermediate", "deriveddatacache", ".git", ".ssh", ".aws"}
CAPTURE_SOURCES = {"room.glb", "floor-plan.png"}


def profile_markers():
    profiles = {os.environ.get("USERPROFILE", ""), os.environ.get("HOME", "")}
    markers = set()
    for profile in profiles:
        if not profile or PurePosixPath(profile.replace("\\", "/")).parent.name.lower() not in {"users", "home"}:
            continue
        for sep in ("\\", "/", "\\\\"):
            name = profile.replace("\\", "/").replace("/", sep).lower()
            for encoding in ("utf-8", "utf-16le"):
                markers.add(name.encode(encoding))
    return markers


def inspect_archive(path):
    markers = profile_markers()
    findings = []
    with zipfile.ZipFile(path) as archive:
        for entry in archive.infolist():
            filename = PurePosixPath(entry.filename.replace("\\", "/").lower())
            if (PRIVATE_FOLDERS.intersection(filename.parts) or filename.suffix in {".pdb", ".log", ".pfx", ".key"}
                    or filename.name in {".env", ".netrc", ".git-credentials"}
                    or filename.name in CAPTURE_SOURCES
                    or filename.as_posix().startswith(("tools/art/scanroom/", "tools/art/primavera/"))):
                findings.append((entry.filename, "private or diagnostic file"))
            tail = b""
            with archive.open(entry) as src:
                while chunk := src.read(4 * 1024 * 1024):
                    block = tail + chunk
                    folded = block.lower()
                    if any(marker in folded for marker in markers):
                        findings.append((entry.filename, "build account home path"))
                        break
                    if any(pattern.search(block) for pattern in SECRETS):
                        findings.append((entry.filename, "credential signature"))
                        break
                    tail = block[-1024:]
    return findings


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zip", required=True, type=Path)
    args = parser.parse_args()
    problems = inspect_archive(args.zip)
    for name, category in problems:
        print(f"{category}: {name}", file=sys.stderr)
    if problems:
        sys.exit(1)
    print("Windows ZIP passed the build-profile and credential checks.")
