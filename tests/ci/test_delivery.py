# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import ci_scope
import release_assets as assets
import release_gate as gate


class Scope(unittest.TestCase):
    def test_paths(self):
        def jobs(*paths):
            return {k for k, v in ci_scope.select(paths, "auto").items() if v}

        self.assertEqual(jobs("docs/reference/modules.md"), set())
        self.assertEqual(jobs("src/rendering/a.cpp"), {"native", "unit"})
        self.assertEqual(jobs("src/gpu/backends/webgpu/x.cpp"), {"webgpu"})
        self.assertEqual(jobs("src/gpu/backends/webgpu/x.cpp", "src/rendering/a.cpp"),
                         {"webgpu", "native", "unit"})
        self.assertEqual(jobs("examples/model_viewer/main.cpp"), {"native", "desktop"})
        self.assertEqual(jobs("cmake/granit_version.cmake"), ci_scope.FULL)
        self.assertEqual(jobs("include/api.h", "docs/api.md"), ci_scope.FULL)
        self.assertEqual(jobs("unknown"), {"native", "webgpu"})

    def test_required(self):
        plan = ci_scope.select([], "headers")
        results = {name: {"result": "success"} for name in
                   ("documentation", "classify", "native", "windows", "static", "webgpu-compile")}
        ci_scope.validate(plan, results)
        for bad in ("failure", "skipped", "cancelled", None):
            results["windows"] = {"result": bad}
            with self.assertRaises(ValueError):
                ci_scope.validate(plan, results)


class Candidate(unittest.TestCase):
    def setUp(self):
        (ROOT / "build").mkdir(exist_ok=True)
        temp = tempfile.TemporaryDirectory(dir=ROOT / "build")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.info = assets.identity("1.2.3", "a" * 40, "42", "1")
        self.inputs = self.root / "inputs"
        self.dist = self.root / "dist"
        for preset in assets.PRESETS:
            folder = self.inputs / f"sdk-{preset}-1"
            folder.mkdir(parents=True)
            archive = folder / f"granit-{preset}.tar.gz"
            archive.write_bytes(preset.encode())
            (folder / (archive.name + ".sha256")).write_text(assets.digest(archive))

    def test_files(self):
        assets.collect(self.inputs, self.dist, self.info)
        trusted = assets.digest(self.dist / assets.MANIFEST)
        assets.verify(self.dist, self.info, trusted)
        for path in list(self.dist.iterdir()):
            data = path.read_bytes()
            path.write_bytes(data + b"!")
            with self.assertRaises(ValueError):
                assets.verify(self.dist, self.info, trusted)
            path.rename(self.dist / "unexpected")
            with self.assertRaises(ValueError):
                assets.verify(self.dist, self.info, trusted)
            (self.dist / "unexpected").unlink()
            with self.assertRaises(ValueError):
                assets.verify(self.dist, self.info, trusted)
            path.write_bytes(data)
        with self.assertRaises(ValueError):
            assets.verify(self.dist, dict(self.info, commit="b"*40), trusted)
        with self.assertRaises(ValueError):
            assets.collect(self.inputs, self.root / "mixed", dict(self.info, attempt="2"))
        next(self.inputs.glob("*/*.tar.gz")).write_bytes(b"changed")
        with self.assertRaises(ValueError):
            assets.collect(self.inputs, self.root / "changed", self.info)

    def test_run(self):
        run = dict(path=".github/workflows/candidate.yml", event="workflow_dispatch",
                   status="completed", conclusion="success", head_repository={"full_name": gate.REPO},
                   head_branch="release/1.2.3", head_sha=self.info["commit"], id=42, run_attempt=1)
        gate.check_run(self.info, run)
        for k, v in (("conclusion", "cancelled"), ("event", "pull_request"),
                     ("head_sha", "b"*40), ("run_attempt", 2), ("head_branch", "other")):
            with self.assertRaises(ValueError):
                gate.check_run(self.info, dict(run, **{k: v}))

    def test_release_docs(self):
        version = "1.2.3"
        scripts = self.root / "scripts"
        cmake = self.root / "cmake"
        versions = self.root / "docs/versions"
        for folder in (scripts, cmake, versions):
            folder.mkdir(parents=True)
        gate_file = scripts / "check_release_docs.cmake"
        gate_file.write_bytes((ROOT / "scripts" / gate_file.name).read_bytes())
        (cmake / "granit_version.cmake").write_text('set(GRANIT_PROJECT_VERSION "1.2.3")')
        page = versions / "v1.2.3.md"
        page.write_bytes("## 状态\n完成\n## 实施计划\n**已完成。**\n## 发布门槛\n齐备\n".encode())
        (versions / "v1.2.3-acceptance.md").write_bytes("## 发布状态\n待授权\n".encode())
        changes = self.root / "CHANGELOG.md"
        changes.write_bytes(b"## 1.2.3 - 2026-01-01\nSDK\n")

        def check(requested):
            return subprocess.run(["cmake", "-DGRANIT_VERSION=" + requested, "-P", str(gate_file)],
                                  cwd=self.root, capture_output=True).returncode

        self.assertEqual(check(version), 0)
        self.assertNotEqual(check("1.2.4"), 0)
        changes.write_bytes(b"## 1.2.3 - 2026-01-01\n")
        self.assertNotEqual(check(version), 0)

    def test_ff_and_merge(self):
        # 在临时仓库模拟快进和产生新 SHA 的常规合并，不访问真实远端。
        def git(*args):
            return subprocess.check_output(
                ["git", "-c", "user.name=Test", "-c", "user.email=test@example.invalid",
                 "-c", "commit.gpgsign=false", *args], cwd=self.root, text=True).strip()

        git("init", "-q", "-b", "main")
        (self.root / "include").mkdir()
        (self.root / "include/api.h").write_bytes(b"// test\n")
        git("add", "include/api.h")
        git("commit", "-qm", "base", "--allow-empty")
        base = git("rev-parse", "HEAD")
        branch = "release/1.2.3"
        git("switch", "-qc", branch)
        git("mv", "include/api.h", "README.md")
        git("commit", "-qm", "candidate", "--allow-empty")
        sha = git("rev-parse", "HEAD")
        plan = subprocess.check_output(
            [sys.executable, str(ROOT / "scripts/ci_scope.py"), "select", base, sha, "auto"],
            cwd=self.root)
        self.assertEqual(json.loads(plan), ci_scope.select([], "headers"))
        self.info["commit"] = sha
        git("switch", "-q", "main")

        def check(phase, tag=None):
            refs = {"refs/heads/main": git("rev-parse", "HEAD"),
                    "refs/heads/" + branch: git("rev-parse", branch)}
            if tag:
                refs["refs/tags/v1.2.3"] = tag
            gate.check_refs(phase, self.info, refs, base, branch,
                            lambda a, b: git("merge-base", a, b) == a)

        check("ff")
        git("merge", "--ff-only", branch)
        check("tag")
        check("publish", sha)
        with self.assertRaises(ValueError):
            check("download", base)
        with self.assertRaises(ValueError):
            check("tag", sha)
        git("switch", "-qc", "alternative", base)
        git("merge", "--no-ff", "-qm", "merge", branch)
        with self.assertRaises(ValueError):
            check("ff")
        with self.assertRaises(ValueError):
            check("tag")
        self.info["commit"] = git("rev-parse", "HEAD")
        check("tag")
