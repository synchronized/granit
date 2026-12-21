# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""消费目录拒绝残缺输入，在创建构建树和运行程序之前失败。"""

from pathlib import Path
import subprocess
import tempfile
import unittest

PACKAGING = Path(__file__).resolve().parents[1] / "packaging"


class Isolation(unittest.TestCase):
    def test_existing_tree_is_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            marker = root / "A"
            marker.write_bytes(b"preserve")
            result = subprocess.run(
                ["cmake", f"-Dwork={root}", "-Darchive=unused", "-Dmanifest=unused",
                 "-Dpreset=unused", "-Ddigest=unused", "-P", PACKAGING / "isolated.cmake"],
                capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(root.name.encode(), result.stderr)
            self.assertEqual(marker.read_bytes(), b"preserve")
            self.assertEqual(list(root.iterdir()), [marker])

    def test_missing_runtime_assets(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            script = root / "check.cmake"
            script.write_text(
                'include("' + (PACKAGING / "deployment.cmake").as_posix() + '")\n'
                'run_deployment("${CMAKE_CURRENT_LIST_DIR}/deploy")\n', encoding="utf-8")
            assets = root / "deploy" / "shaders"
            assets.mkdir(parents=True)
            for name in ("standard", "test"):
                with self.subTest(name=name):
                    result = subprocess.run(["cmake", "-P", script], capture_output=True)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(f"{name}.grshlib".encode(), result.stderr)
                    (assets / f"{name}.grshlib").write_bytes(b"fixture")
