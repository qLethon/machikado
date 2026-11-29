"""Poll GitHub's main-branch release requests from the Windows UE workstation."""

import argparse
import contextlib
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import traceback
import zipfile


REPO = "qLethon/machikado"
REMOTE = f"https://github.com/{REPO}.git"
ZIP_NAME = "Mapwar-Online-Windows.zip"
TAG = re.compile(r"windows-([0-9a-f]{40})\Z")
API = f"repos/{REPO}"


def run(args, **options):
    return subprocess.run(args, check=True, stderr=sys.stderr, creationflags=subprocess.CREATE_NO_WINDOW,
                          **options)


def output(*args):
    return run(args, stdout=subprocess.PIPE, encoding="utf-8").stdout.strip()


def api(path, *args):
    return json.loads(output("gh", "api", path, *args))


def releases():
    pages = api(f"{API}/releases?per_page=100", "--paginate", "--slurp")
    return [r for page in pages for r in page]


def queued(r):
    match = TAG.fullmatch(r["tag_name"])
    return bool(match and r["draft"] and not r["prerelease"] and
                r["target_commitish"] == match[1] and r["author"]["login"] == "github-actions[bot]")


def set_status(sha, state, description, url):
    api(f"{API}/statuses/{sha}", "-f", "context=release/windows", "-f", f"state={state}",
        "-f", f"description={description}", "-f", f"target_url={url}")


def assert_tag(checkout, tag, sha):
    refs = output("git", "-C", checkout, "ls-remote", "origin",
                  f"refs/tags/{tag}", f"refs/tags/{tag}^{{}}").splitlines()
    commits = {ref: value for value, ref in (line.split() for line in refs)}
    commit = commits.get(f"refs/tags/{tag}^{{}}", commits.get(f"refs/tags/{tag}"))
    if commit and commit != sha:
        raise ValueError("The release tag already names a different commit")


def clone_main(state, owner):
    checkout = state / "checkout"
    if not (checkout / ".git").is_dir():
        # Use existing local Git objects as a download cache; only the public
        # remote's main ref is fetched. The resulting checkout is independent.
        run(["git", "clone", "--reference-if-able", owner, "--dissociate",
                        "--no-tags", "--single-branch", "--branch", "main",
                        REMOTE, checkout], stdout=sys.stdout)
    if output("git", "-C", checkout, "remote", "get-url", "origin") != REMOTE:
        raise ValueError("Unexpected build checkout remote")
    refresh_main(checkout)
    return checkout


def refresh_main(checkout):
    run(["git", "-C", checkout, "fetch", "--no-tags", "origin",
         "+refs/heads/main:refs/remotes/origin/main"], stdout=sys.stdout)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_archive(archive, sha):
    if not 0 < archive.stat().st_size < 2 * 1024**3:
        raise ValueError("Windows ZIP is outside GitHub's single-asset size limit")
    with zipfile.ZipFile(archive) as z:
        marker = json.loads(z.read("machikado-release.json").decode("utf-8-sig"))
        required = {"Play-UE.cmd", "Tools/Update/run_windows.ps1", "Mapwar.exe",
                    "Mapwar/Binaries/Win64/Mapwar.exe", "ThirdParty/MapwarPeer-Licenses.zip"}
        if marker.get("commit") != sha or marker.get("schema") != 1 or not required.issubset(z.namelist()):
            raise ValueError("The packaged launch files or release commit do not match the request")


def tested_archive(checkout, owner, state, sha):
    if output("git", "-C", checkout, "status", "--porcelain=v1", "--untracked-files=normal"):
        raise ValueError("The private build checkout contains uncommitted changes")
    run(["git", "-C", checkout, "checkout", "-B", "main", sha], stdout=sys.stdout)
    if output("git", "-C", checkout, "rev-parse", "HEAD") != sha:
        raise ValueError("The build checkout is not the requested commit")
    archive = checkout / "Build" / "Pin" / ZIP_NAME
    receipt = state / "last-tested.json"
    cached = json.loads(receipt.read_text(encoding="utf-8")) if receipt.exists() else {}
    if cached.get("commit") == sha and archive.is_file() and digest(archive) == cached["sha256"]:
        verify_archive(archive, sha)
        return archive

    # UAT archives by copying. Start with an empty destination so a file
    # removed by this revision cannot survive in the published package.
    publish_dir = archive.parent
    if publish_dir.is_dir():
        if publish_dir.resolve() != state.resolve() / "checkout" / "Build" / "Pin":
            raise ValueError("Unexpected build output path")
        shutil.rmtree(publish_dir)
    env = {**os.environ, "MAPWAR_STAGE_OWNER": str(owner)}
    for options in [("-Check",), ("-Package", "-RoomTest")]:
        run([str(checkout / "Play-UE.cmd"), *options, "-AllowConcurrentPlay"],
            cwd=checkout, env=env, stdout=sys.stdout)
    verify_archive(archive, sha)
    checksum = digest(archive)
    temporary = receipt.with_suffix(".tmp")
    temporary.write_text(json.dumps({"commit": sha, "sha256": checksum}), encoding="utf-8")
    temporary.replace(receipt)
    return archive


def upload(checkout, release, archive, newer_release_exists):
    sha = release["target_commitish"]
    tag = release["tag_name"]
    path = f"{API}/releases/{int(release['id'])}"
    assert_tag(checkout, tag, sha)
    current = api(path)
    if not queued(current) or current["tag_name"] != tag:
        raise ValueError("The draft changed before upload")
    # Audit every artifact, including when retrying a previously tested ZIP.
    run([str(Path(sys.executable).with_name("python.exe")),
         str(checkout / "Tools/Release/check_publication.py"), "--zip", str(archive)],
        cwd=checkout, stdout=sys.stdout)
    checksum = digest(archive)
    sidecar = archive.with_suffix(".zip.sha256")
    sidecar.write_bytes(f"{checksum}  {ZIP_NAME}\n".encode("ascii"))
    expected = {archive.name: (archive, "sha256:" + checksum),
                sidecar.name: (sidecar, "sha256:" + digest(sidecar))}
    existing = {a["name"]: a for a in current["assets"]}
    if existing.keys() - expected.keys():
        raise ValueError("Unexpected additional assets on this release draft")
    for name, (file, wanted) in expected.items():
        if existing.get(name, {}).get("digest") != wanted:
            run(["gh", "release", "upload", tag, str(file), "--repo", REPO, "--clobber"], stdout=sys.stdout)
    current = api(path)
    actual = {a["name"]: (a["size"], a["digest"]) for a in current["assets"] if a["state"] == "uploaded"}
    wanted = {name: (file.stat().st_size, value) for name, (file, value) in expected.items()}
    if not queued(current) or current["tag_name"] != tag or current["target_commitish"] != sha or actual != wanted:
        raise ValueError("The GitHub release draft and verified Windows files differ")
    refresh_main(checkout)
    if sha not in output("git", "-C", checkout, "rev-list", "--first-parent", "origin/main").splitlines():
        raise ValueError("The requested revision is no longer part of main")
    assert_tag(checkout, tag, sha)
    published = api(path, "--method", "PATCH", "-F", "draft=false",
                    "-f", "make_latest=" + ("false" if newer_release_exists else "true"))
    if published["draft"] or published["tag_name"] != tag:
        raise ValueError("GitHub did not publish the expected release")
    return published["html_url"]


def process(state, owner, force_retry):
    all_releases = releases()
    pending = [r for r in all_releases if queued(r)]
    if not pending:
        return
    checkout = clone_main(state, owner)
    lineage = {commit: i for i, commit in enumerate(
        output("git", "-C", checkout, "rev-list", "--first-parent", "--reverse", "origin/main").splitlines())}
    # Only actual main-line commits can reach the compiler. A PR head or
    # manually constructed unrelated draft never runs on this machine.
    pending = sorted((r for r in pending if r["target_commitish"] in lineage),
                     key=lambda r: lineage[r["target_commitish"]])
    published = [lineage[m[1]] for r in all_releases if not r["draft"] and not r["prerelease"]
                 and (m := TAG.fullmatch(r["tag_name"])) and m[1] in lineage]
    newest = max(published, default=-1)
    failed = []
    for r in pending:
        sha = r["target_commitish"]
        retry = state / (sha + ".retry")
        if not force_retry and retry.exists() and time.time() - retry.stat().st_mtime < 3600:
            continue
        try:
            set_status(sha, "pending", "Building and testing on the Windows UE workstation", r["html_url"])
            assert_tag(checkout, r["tag_name"], sha)
            archive = tested_archive(checkout, owner, state, sha)
            url = upload(checkout, r, archive, newest > lineage[sha])
            newest = max(newest, lineage[sha])
            set_status(sha, "success", "Verified Windows release available", url)
            retry.unlink(missing_ok=True)
            print("Published", url, flush=True)
        except Exception as exc:
            print(f"Build for {sha} failed: {exc}", file=sys.stderr, flush=True)
            retry.touch()
            failed.append(sha)
            set_status(sha, "failure", "Build or verification failed; see the Windows builder log", r["html_url"])
    if failed:
        raise RuntimeError("Failed release requests: " + ", ".join(failed))


@contextlib.contextmanager
def worker_lock(path):
    import msvcrt
    with path.open("a+b") as lock:
        lock.seek(0)
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            yield False
            return
        try:
            yield True
        finally:
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_UNLCK, 1)


def poll(state, owner, retry):
    with worker_lock(state / "worker.lock") as acquired:
        if acquired:
            # Scheduled Task launches pythonw. Also direct native child-process
            # output into the private local log, never into a GitHub summary.
            log = state / ("builder-" + datetime.date.today().isoformat() + ".log")
            with log.open("a", encoding="utf-8", buffering=1) as stream, \
                    contextlib.redirect_stdout(stream), contextlib.redirect_stderr(stream):
                try:
                    process(state, owner, retry)
                except Exception:
                    traceback.print_exc()
                    return 1
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage-owner", type=Path, required=True)
    parser.add_argument("--retry", action="store_true", help="Retry failed drafts immediately.")
    parser.add_argument("--watch", action="store_true", help="Poll continuously while the Startup registration is enabled.")
    args = parser.parse_args()
    state = Path(os.environ["LOCALAPPDATA"]) / "MachikadoRelease"
    state.mkdir(exist_ok=True)
    owner = args.stage_owner.resolve(strict=True)
    if not (owner / "Mapwar.uproject").is_file():
        raise ValueError("The primary stage owner's project was not found")
    if not args.watch:
        return poll(state, owner, args.retry)
    with worker_lock(state / "watcher.lock") as acquired:
        while acquired and (state / "watch.enabled").is_file():
            poll(state, owner, False)
            time.sleep(300)
    return 0


if __name__ == "__main__":
    sys.exit(main())
