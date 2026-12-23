# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

import hashlib
import io
import json
import tarfile
from pathlib import Path
import shutil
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
        self.assertEqual(jobs("examples/headless/README.md"), set())
        self.assertEqual(jobs("examples/headless/README.md", "examples/headless/host.h"),
                         {"native", "desktop"})
        self.assertEqual(jobs("src/rendering/a.cpp"), {"native", "unit"})
        self.assertEqual(jobs("src/gpu/backends/webgpu/x.cpp"), {"webgpu"})
        self.assertEqual(jobs("src/gpu/backends/webgpu/x.cpp", "src/rendering/a.cpp"),
                         {"webgpu", "native", "unit"})
        self.assertEqual(jobs("examples/model_viewer/main.cpp"), {"native", "desktop"})
        self.assertEqual(jobs("examples/model_viewer/tests/main.cpp"), {"native", "desktop"})
        self.assertIn("desktop", jobs("tools/CMakeLists.txt"))
        self.assertIn("desktop", jobs("src/standard/shader_programs.h"))
        self.assertEqual(jobs("tools/shader_compiler/main.cpp"), {"native", "desktop", "webgpu"})
        for path in ("src/formats/shader/codec.h", "include/granit/gpu/shader/binding.h",
                     "include/granit/gpu/shader/artifact.h"):
            self.assertEqual(jobs(path), ci_scope.FULL | {"desktop"})
        self.assertEqual(jobs("src/formats/shader/spirv_storage.h"), {"native", "desktop"})
        for path in ("src/shared/resource_shape.h", "src/shared/vector_checks.h",
                     "src/rendering/draw_list_access.h"):
            self.assertEqual(jobs(path), {"native", "webgpu"})
        self.assertEqual(jobs("src/shared/resource_shape.h", "src/formats/shader/spirv_storage.h"),
                         {"native", "desktop", "webgpu"})
        self.assertEqual(jobs("tests/support/shaders/assets.cmake"), ci_scope.FULL)
        for name in ("standard.grshlib", "test.grshlib"):
            self.assertEqual(jobs("tests/assets/shaders/" + name), ci_scope.FULL | {"desktop"})
        self.assertEqual(jobs("cmake/granit_version.cmake"), ci_scope.FULL)
        self.assertEqual(jobs("include/api.h", "docs/api.md"), ci_scope.FULL)
        self.assertEqual(jobs("unknown"), {"native", "webgpu"})

    def test_release_diff(self):
        with tempfile.TemporaryDirectory() as tmp:
            def git(*args):
                return subprocess.check_output(
                    ["git", "-C", tmp, "-c", "user.name=CI", "-c", "user.email=ci@example.org",
                     "-c", "commit.gpgsign=false", "-c", "core.autocrlf=false", *args], text=True
                ).strip()

            def plan(suite="auto"):
                result = subprocess.check_output(
                    [sys.executable, ROOT / "scripts/ci_scope.py", "select", base, "HEAD", suite],
                    cwd=tmp, text=True
                )
                return json.loads(result)

            git("init", "-q")
            path = Path(tmp) / ci_scope.VERSION_FILE
            path.parent.mkdir()
            old = b'set(GRANIT_PROJECT_VERSION "1.2.3")\n'
            new = old.replace(b"1.2.3", b"1.3.0")
            path.write_bytes(old)
            git("add", ".")
            git("commit", "-qm", "base")
            base = git("rev-parse", "HEAD")
            path.write_bytes(new)
            git("commit", "-qam", "version")
            light = {**ci_scope.select([], "auto"), "release": "1.3.0"}
            self.assertEqual(plan(), light)
            self.assertEqual(plan("headers"), ci_scope.select([], "headers"))
            (Path(tmp) / "CHANGELOG.md").write_bytes(b"changes\n")
            git("add", ".")
            git("commit", "-qm", "docs")
            self.assertEqual(plan(), light)

            full = ci_scope.select([ci_scope.VERSION_FILE], "auto")
            for data in (new + b"include(extra.cmake)\n", new * 2, new.replace(b"1.3.0", b"bad")):
                path.write_bytes(data)
                git("commit", "-qam", "logic")
                self.assertEqual(plan(), full)
            path.unlink()
            git("commit", "-qam", "delete")
            self.assertEqual(plan(), full)
            original = base
            base = git("rev-parse", "HEAD")
            path.write_bytes(new)
            git("add", ".")
            git("commit", "-qm", "add")
            self.assertEqual(plan(), full)
            base = original
            self.assertEqual(plan(), light)
            git("update-index", "--chmod=+x", ci_scope.VERSION_FILE)
            git("commit", "-qm", "mode")
            self.assertEqual(plan(), full)
            git("update-index", "--chmod=-x", ci_scope.VERSION_FILE)
            (Path(tmp) / "main.cpp").write_bytes(b"// code\n")
            git("add", ".")
            git("commit", "-qm", "mixed")
            self.assertEqual(plan(), full)
            (path.parent / "dependencies").mkdir()
            (path.parent / "dependencies/caors_pin.cmake").write_bytes(b"# pin\n")
            git("add", ".")
            git("commit", "-qm", "dependency")
            self.assertEqual(plan(), dict(full, desktop=True))

    def test_release_required(self):
        plan = {**ci_scope.select([], "auto"), "release": "1.2.3"}
        results = {name: {"result": "skipped"} for name in
                   ("native", "windows", "static", "webgpu-compile")}
        results.update(classify={"result": "success"}, documentation={"result": "success"})
        ci_scope.validate(plan, results)
        for bad in (dict(plan, release=""), dict(plan, windows=True)):
            with self.assertRaises(ValueError):
                ci_scope.validate(bad, results)
        results["documentation"]["result"] = "failure"
        with self.assertRaises(ValueError):
            ci_scope.validate(plan, results)

    def test_build_inputs(self):
        for path in ("cmake/README.md", "tests/cmake/check_documentation.cmake",
                     "tests/ci/test_documentation.py"):
            with self.subTest(path=path):
                self.assertFalse(any(ci_scope.select([path], "auto").values()))
                self.assertEqual(ci_scope.select([path, "CMakeLists.txt"], "auto"),
                                 ci_scope.select(["CMakeLists.txt"], "auto"))
        for path in ("include/granit/rendering/material_layout.h", "src/material_layout/layout.cpp",
                     "include/granit/shader_tools/compiler.h", "cmake/dependencies/slang.cmake",
                     "cmake/toolchain/download_shader_toolchain.cmake", "cmake/granit_imgui.cmake",
                     "cmake/granit_embed_shader_library.cmake",
                     "cmake/dependencies/spirv.cmake", "CMakeLists.txt", "src/CMakeLists.txt",
                     "cmake/packaging/install.cmake", "cmake/dependencies/granit.cmake",
                     "cmake/dependencies/caors_pin.cmake", "cmake/dependencies/caors_build.cmake",
                     "cmake/dependencies/caors_consumer.cmake.in",
                     "cmake/packaging/GranitShaderToolsConfig.cmake.in", "tests/CMakeLists.txt"):
            with self.subTest(path=path):
                plan = ci_scope.select([path], "auto")
                self.assertEqual({k for k, v in plan.items() if v}, ci_scope.FULL | {"desktop"})

    def test_consumers(self):
        for path in ("examples/headless/graph_minimal.cpp", "examples/shader_program/main.cpp",
                     "tests/shader_tools/host.cpp", "benchmarks/profiling/benchmark.cpp"):
            with self.subTest(path=path):
                plan = ci_scope.select([path, "src/rendering/view.cpp"], "auto")
                self.assertTrue(plan["desktop"] and plan["native"])
                self.assertFalse(plan["unit"])
        for path in ("tests/stress/submission.inc", "tests/regression/rendering/mask_case.h",
                     "tests/backends/common/windows.inc", "tests/backends/internal/shader_fault.cpp",
                     "tests/support/drive.h"):
            self.assertEqual({k for k, v in ci_scope.select([path], "auto").items() if v},
                             ci_scope.FULL | {"desktop"})
        plan = ci_scope.select(["tests/backends/common/progress.cpp"], "auto")
        self.assertTrue(plan["static"] and plan["webgpu"])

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
        self.source = self.inputs / "source-1/granit-source.tar.gz"
        self.source.parent.mkdir(parents=True)
        self.make_source()
        for preset in assets.PRESETS:
            folder = self.inputs / f"sdk-{preset}-1"
            folder.mkdir(parents=True)
            archive = folder / f"granit-{preset}.tar.gz"
            self.make_sdk(preset, archive)

    split_cli = ("tools/shader_compiler/commands.h", "tools/shader_compiler/compile.cpp",
                 "tools/shader_compiler/standard.cpp", "tools/shader_compiler/inspect.cpp",
                 "tools/shader_compiler/embed.cpp", "src/standard/shader_programs.h",
                 "src/formats/shader/standard_program.h")
    layout = (*split_cli, "tools/CMakeLists.txt", "src/CMakeLists.txt", "cmake/packaging/install.cmake",
              "cmake/packaging/GranitConfig.cmake.in",
              "cmake/packaging/GranitShaderToolsConfig.cmake.in",
              "cmake/packaging/GranitMaterialLayoutConfig.cmake.in",
              "src/material_layout/CMakeLists.txt", "src/material_layout/layout.cpp",
              "include/granit/rendering/material_layout.h",
              "include/granit/standard/slang/effects.slangh")

    def test_package_layout(self):
        preset = "windows-clang-release"
        for name in ("granit/lib/granit_material_layout.lib",
                     "granit/include/granit/standard/slang/effects.slangh"):
            self.assertNotIn(name, assets.components(preset, "0.84.0"))
            self.assertIn(name, assets.components(preset, "0.85.0"))
        for version, package in (("0.79.0", "GranitGPU"), ("0.80.0", "Granit")):
            paths = assets.components(preset, version)
            self.assertIn(f"granit/lib/cmake/{package}/{package}Config.cmake", paths)
            self.assertIn(f"granit/share/licenses/{package}/LICENSE", paths)

    def make_source(self, commit=None, extra=None, omit=()):
        paths = [*self.layout, "CMakeLists.txt", "LICENSE", "cmake/granit_version.cmake",
                 "include/granit/gpu/device.h", "src/gpu/CMakeLists.txt",
                 "tools/shader_compiler/CMakeLists.txt", "tools/shader_compiler/main.cpp"]
        paths = [path for path in paths if path not in omit]
        if extra:
            paths.append(extra)
        with tarfile.open(self.source, "w:gz", format=tarfile.PAX_FORMAT,
                          pax_headers={"comment": commit or self.info["commit"]}) as archive:
            for path in paths:
                entry = tarfile.TarInfo("granit/" + path)
                entry.size = 1
                archive.addfile(entry, io.BytesIO(b"x"))

    def test_host_compiler_sources(self):
        compiler = ("tools/shader_compiler/CMakeLists.txt", "tools/shader_compiler/main.cpp")
        for missing in compiler + self.layout:
            with self.subTest(missing=missing):
                self.make_source(omit=(missing,))
                with self.assertRaisesRegex(ValueError, "源码包缺少"):
                    assets.source_entry(self.source, self.info)
        self.make_source(extra="tools/shader_compiler/untracked.bin")
        with self.assertRaisesRegex(ValueError, "无效源码条目"):
            assets.source_entry(self.source, self.info)
        self.make_source(omit=self.split_cli)
        assets.source_entry(self.source, dict(self.info, version="0.85.0"))
        self.make_source(omit=self.layout)
        assets.source_entry(self.source, dict(self.info, version="0.79.0"))
        self.make_source(omit=compiler + self.layout)
        assets.source_entry(self.source, dict(self.info, version="0.77.0"))

    def test_source_only(self):
        assets.collect(self.inputs, self.dist, self.info)
        self.assertEqual({p.name for p in self.dist.iterdir()},
                         {"granit-1.2.3.tar.gz", assets.MANIFEST, "SHA256SUMS"})
        manifest = json.loads((self.dist / assets.MANIFEST).read_bytes())
        self.assertEqual(set(manifest["validation"]), set(assets.PRESETS))
        self.assertEqual(set(manifest["artifacts"]), {"granit-1.2.3.tar.gz"})
        self.assertEqual(len((self.dist / "SHA256SUMS").read_text().splitlines()), 2)
        path = self.dist / "granit-1.2.3.tar.gz"
        self.assertEqual(path.read_bytes(), self.source.read_bytes())
        trusted = assets.digest(self.dist / assets.MANIFEST)
        with self.assertRaisesRegex(ValueError, "运行尝试"):
            assets.collect(self.inputs, self.root / "mixed", dict(self.info, attempt="2"))
        path.write_bytes(b"!" * path.stat().st_size)
        with self.assertRaisesRegex(ValueError, "源码归档"):
            assets.verify(self.dist, self.info, trusted)
        self.make_source(commit="b" * 40)
        with self.assertRaisesRegex(ValueError, "提交"):
            assets.collect(self.inputs, self.root / "wrong", self.info)
        self.make_source(extra="../escape")
        with self.assertRaisesRegex(ValueError, "路径"):
            assets.collect(self.inputs, self.root / "escape", self.info)
        self.make_source(extra="src/changed.cpp")
        with self.assertRaisesRegex(ValueError, "同一源码包"):
            assets.collect(self.inputs, self.root / "changed", self.info)

    def make_sdk(self, preset, archive, change=None):
        web = preset == "emscripten-release"
        windows = preset.startswith("windows")
        deps = ["caors", "caors-build", "glm"]
        if not web:
            deps.extend(["volk", "Vulkan-Headers", "SPIRV-Headers", "SPIRV-Reflect"])
        pins = {name: dict(version="1.0.0", sha256="c" * 64) for name in deps}
        build = dict(version="1.2.3", generator="Ninja", compiler_version="17.0",
                     arch="wasm32" if web else "AMD64" if windows else "x86_64",
                     abi="emscripten" if web else "msvc" if windows else "itanium-elf",
                     compiler="MSVC" if windows else "GNU" if "-gcc-" in preset else "Clang",
                     system="Emscripten" if web else "Windows" if windows else "Linux",
                     linkage="STATIC" if web or "-static-" in preset else "SHARED",
                     pointer_bytes=4 if web else 8, backend="WEBGPU" if web else "VULKAN",
                     dependencies=pins)
        if web:
            build["emscripten"] = "5.0.6"
            pins["emdawnwebgpu"] = dict(version="v20251002.162335", sha512="b" * 128)
        payload = {name: b"example" for name in assets.components(preset, self.info["version"])}
        files = {name: dict(size=len(data), sha256=hashlib.sha256(data).hexdigest())
                 for name, data in payload.items()}
        record = dict(schema=1, preset=preset, config="Release", commit="a" * 40,
                      run="42", attempt="1", source_sha256=assets.digest(self.source),
                      build=build, files=files)
        if preset.startswith("linux-") and build["linkage"] == "SHARED":
            path = "caors/lib/libcaors.so"
            version = pins["caors"]["version"]
            soname = version.rsplit(".", 1)[0]
            payload[f"{path}.{version}"] = payload.pop(path)
            files[f"{path}.{version}"] = files.pop(path)
            files[path] = {"link": f"libcaors.so.{soname}"}
            files[f"{path}.{soname}"] = {"link": f"libcaors.so.{version}"}
        if change:
            change(payload, record)
        payload["sdk.json"] = json.dumps(record).encode()
        with tarfile.open(archive, "w:gz") as tar:
            for name, item in files.items():
                if "link" in item:
                    entry = tarfile.TarInfo(name)
                    entry.type = tarfile.SYMTYPE
                    entry.linkname = item["link"]
                    tar.addfile(entry)
            for name, data in payload.items():
                entry = tarfile.TarInfo(name)
                entry.size = len(data)
                tar.addfile(entry, io.BytesIO(data))
        archive.with_name(archive.name + ".sha256").write_text(assets.digest(archive))

    def test_offline(self):
        assets.collect(self.inputs, self.dist, self.info)
        manifest = self.dist / assets.MANIFEST
        trusted = assets.digest(manifest)
        preset = "windows-msvc-release"
        path = self.inputs / f"sdk-{preset}-1/granit-{preset}.tar.gz"
        # 只带一个平台包、外部清单和脚本，在禁用 site 的独立解释器中运行。
        offline = self.root / "offline"
        offline.mkdir()
        for source in (path, manifest, ROOT / "scripts/release_assets.py"):
            shutil.copyfile(source, offline / source.name)
        subprocess.run([sys.executable, "-I", "-S", "release_assets.py", "verify-sdk",
                        path.name, manifest.name, preset, trusted], cwd=offline,
                       stdout=subprocess.PIPE, check=True)
        with self.assertRaises(ValueError):
            assets.verify_sdk(path, manifest, preset, "0" * 64)
        path.write_bytes(path.read_bytes() + b"!")
        with self.assertRaises(ValueError):
            assets.verify_sdk(path, manifest, preset, trusted)

    def test_broken_link(self):
        preset = "linux-gcc-release"
        archive = self.inputs / f"sdk-{preset}-1/granit-{preset}.tar.gz"
        self.make_sdk(preset, archive,
                      lambda p, r: r["files"]["caors/lib/libcaors.so"].update(link="libcaors.so.9"))
        with self.assertRaisesRegex(ValueError, "断开的链接"):
            assets.collect(self.inputs, self.dist, self.info)

    def test_invalid_payload(self):
        preset = "windows-msvc-release"
        archive = self.inputs / f"sdk-{preset}-1/granit-{preset}.tar.gz"
        dll = "granit/bin/granit_gpu.dll"
        license_path = "caors/share/licenses/caors-build/LICENSE"
        for i, change in enumerate((
            lambda p, r: p.update({dll: b"altered"}),
            lambda p, r: p.update({"granit/extra": b"extra"}),
            lambda p, r: (p.pop(dll), r["files"].pop(dll)),
            lambda p, r: (p.pop(license_path), r["files"].pop(license_path)),
            lambda p, r: r.update(attempt="2"),
            lambda p, r: r["build"].update(linkage="STATIC"),
            lambda p, r: r["build"].update(path="/private"),
            lambda p, r: r["build"]["dependencies"]["glm"].update(sha256="b" * 64),
        )):
            with self.subTest(i=i), self.assertRaises(ValueError):
                self.make_sdk(preset, archive, change)
                assets.collect(self.inputs, self.root / f"bad-{i}", self.info)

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
        next(self.inputs.glob("sdk-*/*.tar.gz")).write_bytes(b"changed")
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
        sections = {
            "交付范围": "运行库",
            "实施计划": "**已完成。**",
            "接入与升级": "无需迁移",
            "专项验收与限制": "已验证安装消费",
            "发布门槛": "核对安装包",
            "发布状态": "[发布记录](https://github.com/synchronized/granit/releases/tag/v1.2.3)",
        }

        def write_page(fields):
            text = "".join(f"## {heading}\n{body}\n" for heading, body in fields.items())
            page.write_bytes(text.encode())

        write_page(sections)
        changes = self.root / "CHANGELOG.md"
        changes.write_bytes(b"## 1.2.3 - 2026-01-01\nSDK\n")

        def check(requested):
            return subprocess.run(["cmake", "-DGRANIT_VERSION=" + requested, "-P", str(gate_file)],
                                  cwd=self.root, capture_output=True).returncode

        self.assertEqual(check(version), 0)
        self.assertNotEqual(check("1.2.4"), 0)
        for heading in sections:
            with self.subTest(empty=heading):
                write_page({**sections, heading: "  "})
                self.assertNotEqual(check(version), 0)
        for heading, body in [
            ("实施计划", "待完成"),
            ("发布状态", "实施中 " + sections["发布状态"]),
            ("发布状态", sections["发布状态"].replace("1.2.3", "1.2.30")),
        ]:
            with self.subTest(invalid=body):
                write_page({**sections, heading: body})
                self.assertNotEqual(check(version), 0)
        # 旧文件不能补足版本页缺失的发布状态。
        (versions / "v1.2.3-acceptance.md").write_bytes("## 发布状态\n待授权\n".encode())
        write_page({k: v for k, v in sections.items() if k != "发布状态"})
        self.assertNotEqual(check(version), 0)
        write_page(sections)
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
