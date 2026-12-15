# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""将宿主 DXC 产物离线翻译为 WGSL，校验通过后才发布输出。"""

import argparse
from pathlib import Path
import subprocess
import tempfile


def translate(source, output, tint, validator):
    if source.resolve() == output.resolve():
        raise ValueError("输入和输出必须分开")
    subprocess.run([validator, "--target-env", "vulkan1.1", source], check=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        candidate = Path(work, "candidate.wgsl")
        subprocess.run([tint, "--input-format", "spirv", "--format", "wgsl",
                        "--validate", "-o", candidate, source], check=True)
        # 从实际交付文本重新解析，防止只验证了中间表示。
        check = Path(work, "check.spv")
        subprocess.run([tint, "-f", "spirv", "-o", check, candidate], check=True)
        subprocess.run([validator, "--target-env", "vulkan1.1", check], check=True)
        data = check.read_bytes()
        candidate.replace(output)
        return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tint", default="tint")
    parser.add_argument("--validator", default="spirv-val")
    args = parser.parse_args()
    translate(args.source, args.output, args.tint, args.validator)
