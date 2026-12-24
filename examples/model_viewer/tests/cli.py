# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""在 SDL 初始化前解析桌面查看器参数，无需窗口或设备。"""

import os
import subprocess
import sys


def invoke(*args):
    return subprocess.run([sys.argv[1], *args], capture_output=True, timeout=10,
                          env={**os.environ, "SDL_VIDEO_DRIVER": "invalid-driver"})


help_result = invoke("--help")
if help_result.returncode or not all(
    name in help_result.stdout for name in
    (b"--model", b"--environment", b"--width", b"--height", b"--exposure")
):
    raise RuntimeError("缺少查看器命令行帮助")

for case in (["--unknown"], ["--width", "0"], ["--height", "-1"], ["--width", "1.5"],
             ["--exposure", "4"], ["--environment"], ["--model", "missing-viewer-file.glb"],
             ["--width", "720", "--width", "800"]):
    result = invoke(*case)
    if result.returncode != 1 or b"--help" not in result.stderr:
        raise RuntimeError(f"未在创建窗口前拒绝 {case}，错误输出 {result.stderr!r}")
