import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

import windows_builder as w


SHA = "a" * 40
OTHER = "b" * 40


def draft():
    return {"tag_name": "windows-" + SHA, "target_commitish": SHA, "id": 41, "draft": True,
            "prerelease": False, "author": {"login": "github-actions[bot]"}, "assets": [],
            "html_url": "https://github.com/qLethon/machikado/releases/tag/windows-" + SHA}


def archive_in(folder):
    archive = folder / w.ZIP_NAME
    with ZipFile(archive, "w") as z:
        z.writestr("machikado-release.json", json.dumps({"schema": 1, "commit": SHA}))
        for name in ["Play-UE.cmd", "Tools/Update/run_windows.ps1", "Mapwar.exe",
                     "Mapwar/Binaries/Win64/Mapwar.exe", "ThirdParty/MapwarPeer-Licenses.zip"]:
            z.writestr(name, b"fixture")
    return archive


class WindowsReleaseTests(unittest.TestCase):
    def test_only_full_sha_main_workflow_drafts_are_queued(self):
        self.assertTrue(w.queued(draft()))
        for changed in [dict(target_commitish=OTHER), dict(tag_name="windows-main"),
                        dict(prerelease=True), dict(draft=False), dict(author={"login": "user"})]:
            self.assertFalse(w.queued(dict(draft(), **changed)))

    def test_tag_points_at_expected_commit_for_both_tag_forms(self):
        tag = "windows-" + SHA
        name = "refs/tags/" + tag
        for refs in ["", f"{SHA}\t{name}", f"{OTHER}\t{name}\n{SHA}\t{name}^{{}}"]:
            with patch.object(w, "output", return_value=refs):
                w.assert_tag(".", tag, SHA)
        with patch.object(w, "output", return_value=f"{OTHER}\t{name}"), self.assertRaises(ValueError):
            w.assert_tag(".", tag, SHA)

    def test_only_matching_archive_commit_is_accepted(self):
        with tempfile.TemporaryDirectory() as temp:
            zip_path = archive_in(Path(temp))
            w.verify_archive(zip_path, SHA)
            with self.assertRaises(ValueError):
                w.verify_archive(zip_path, OTHER)

    def test_unrelated_draft_skipped_before_build(self):
        with patch.object(w, "releases", return_value=[draft()]), patch.object(w, "clone_main"), \
                patch.object(w, "output", return_value=OTHER), patch.object(w, "tested_archive") as build:
            w.process(Path("."), Path("."), True)
            build.assert_not_called()

    def test_editor_writing_tracked_config_stops_before_packaging(self):
        commands = []

        def run(command, **kwargs):
            commands.append(command)

        def output(*args):
            if "status" in args:
                return " M Config/DefaultEngine.ini" if any("-Check" in c for c in commands) else ""
            return SHA

        with tempfile.TemporaryDirectory() as temp, patch.object(w, "run", side_effect=run), \
                patch.object(w, "output", side_effect=output):
            state = Path(temp)
            with self.assertRaisesRegex(ValueError, "uncommitted"):
                w.tested_archive(state / "checkout", state, state, SHA)
            self.assertTrue(any("-Check" in c for c in commands))
            self.assertFalse(any("-Package" in c for c in commands))
            self.assertFalse((state / "last-tested.json").exists())

    def exercise_upload(self, mismatch=False, force_pushed=False, already_newer=False):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            archive = archive_in(root)
            release = draft()
            patch_payload = []

            def api(path, *options):
                if "PATCH" in options:
                    patch_payload.extend(options)
                    return dict(release, draft=False)
                return release

            def command(args, **opts):
                if args[:3] == ["gh", "release", "upload"]:
                    file = Path(args[4])
                    checksum = hashlib.sha256(file.read_bytes()).hexdigest()
                    release["assets"].append({"name": file.name, "size": file.stat().st_size,
                                              "state": "uploaded", "digest": "sha256:" + ("bad" if mismatch else checksum)})

            with patch.object(w, "api", side_effect=api), patch.object(w, "assert_tag"), patch.object(w, "require_clean"), \
                    patch.object(w, "refresh_main"), patch.object(w, "run", side_effect=command), \
                    patch.object(w, "output", return_value=OTHER if force_pushed else SHA):
                if mismatch or force_pushed:
                    with self.assertRaises(ValueError):
                        w.upload(root, release, archive, already_newer)
                    self.assertFalse(patch_payload)
                else:
                    self.assertEqual(w.upload(root, release, archive, already_newer), release["html_url"])
                    self.assertIn("draft=false", patch_payload)
                    self.assertIn("make_latest=false" if already_newer else "make_latest=true", patch_payload)
                    self.assertEqual(archive.with_suffix(".zip.sha256").read_text("ascii"),
                                     f"{w.digest(archive)}  {w.ZIP_NAME}\n")

    def test_verify_then_publish_and_preserve_newer_latest(self):
        self.exercise_upload()
        self.exercise_upload(already_newer=True)

    def test_reject_changed_artifact_or_disappeared_main_revision(self):
        self.exercise_upload(mismatch=True)
        self.exercise_upload(force_pushed=True)


if __name__ == "__main__":
    unittest.main()
