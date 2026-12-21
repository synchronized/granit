# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""在隔离目录验证 Tint 归档恢复，不依赖网络或本机已有缓存。"""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import zipfile


class ToolchainCache(unittest.TestCase):
    def test_host_selection(self):
        tools = Path(__file__).resolve().parents[2] / "cmake/toolchain"
        lock = tools / "GranitShaderToolchainLock.cmake"
        with tempfile.TemporaryDirectory() as tmp:
            script = Path(tmp) / "host.cmake"
            # 同一份锁文件既供独立脚本使用，也供交叉编译工程使用。
            script.write_text("""
set(CMAKE_HOST_SYSTEM_NAME Linux)
include("${LOCK}")
message(STATUS "standalone=${GRANIT_SHADER_TOOLCHAIN_ARCHIVE_NAME}")
function(caors_detect_platform key prefix)
  set(${prefix}_SYSTEM Emscripten PARENT_SCOPE)
  set(${prefix}_HOST_SYSTEM Windows PARENT_SCOPE)
endfunction()
include("${LOCK}")
message(STATUS "project=${GRANIT_SHADER_TOOLCHAIN_ARCHIVE_NAME}")
""", encoding="utf8")
            result = subprocess.run(["cmake", f"-DLOCK={lock.as_posix()}", "-P", str(script)],
                                    capture_output=True, check=True, text=True)
            self.assertRegex(result.stdout, r"standalone=.*-linux-x64[.]tar[.]gz")
            self.assertRegex(result.stdout, r"project=.*-windows-x64[.]zip")

    def test_offline_archive(self):
        tools = Path(__file__).resolve().parents[2] / "cmake/toolchain"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ("download_shader_toolchain.cmake", "verify_shader_toolchain_manifest.cmake"):
                shutil.copyfile(tools / name, root / name)
            archive = root / "archives/shader-toolchain/sample.zip"
            archive.parent.mkdir(parents=True)
            tool = b"test"
            manifest = {"schema": 1, "files": [{
                "path": "bin/tint", "size": len(tool), "role": "tool",
                "sha256": hashlib.sha256(tool).hexdigest(),
            }]}
            with zipfile.ZipFile(archive, "w") as package:
                package.writestr("sample/bin/tint", tool)
                package.writestr("sample/shader-toolchain.json", json.dumps(manifest))
            content = archive.read_bytes()
            digest = hashlib.sha256(content).hexdigest()
            (root / "GranitShaderToolchainLock.cmake").write_text(
                "set(GRANIT_SHADER_TOOLCHAIN_PACKAGE_NAME sample)\n"
                "set(GRANIT_SHADER_TOOLCHAIN_ARCHIVE_NAME sample.zip)\n"
                f"set(GRANIT_SHADER_TOOLCHAIN_ARCHIVE_SHA256 {digest})\n", encoding="utf8")

            def run(timeout=0):
                return subprocess.run([
                    "cmake", "-DDESTINATION=.", "-DCAORS_BUILD_OFFLINE=ON",
                    f"-DCAORS_BUILD_LOCK_TIMEOUT={timeout}", "-P", "download_shader_toolchain.cmake"
                ], cwd=root, capture_output=True)

            archive.unlink()
            self.assertIn("离线缺少".encode(), run().stderr)
            archive.write_bytes(b"broken")
            self.assertIn("摘要不匹配".encode(), run().stderr)
            self.assertEqual(archive.read_bytes(), b"broken")
            archive.write_bytes(content)
            self.assertNotEqual(run(-1).returncode, 0)
            result = run()
            self.assertEqual(result.returncode, 0, result.stderr)
            installed = root / "toolchains/shader-toolchain/sample/bin/tint"
            self.assertEqual(installed.read_bytes(), tool)
            # 同一构建目录再次配置时，自动下载路径仍应经过清单校验。
            shutil.copyfile(tools / "granit_shader_toolchain.cmake",
                            root / "granit_shader_toolchain.cmake")
            (root / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.23)
project(cache_probe NONE)
include(granit_shader_toolchain.cmake)
set(CMAKE_EXECUTABLE_SUFFIX "")
granit_find_shader_toolchain()
""", encoding="utf8")
            configure = ["cmake", "-S", ".", "-B", "build", "-DCAORS_BUILD_OFFLINE=ON",
                         "-DGRANIT_SHADER_TOOLCHAIN_MODE=download",
                         f"-DGRANIT_SHADER_TOOLCHAIN_CACHE_DIR={root.as_posix()}"]
            subprocess.run(configure, cwd=root, capture_output=True, check=True)
            (root / "build/granit-shader-toolchain-root.txt").unlink()
            installed.write_bytes(b"mock")
            for mode in ("download", "auto"):
                repeat = subprocess.run(configure + [f"-DGRANIT_SHADER_TOOLCHAIN_MODE={mode}"],
                                        cwd=root, capture_output=True)
                self.assertNotEqual(repeat.returncode, 0)
                self.assertIn("工具包文件摘要不匹配".encode(), repeat.stderr)
            self.assertNotEqual(run().returncode, 0)
