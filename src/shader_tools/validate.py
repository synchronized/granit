# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""独立校验 Slang 交付的原始 SPIR-V 和 WGSL，不改写任一目标。"""

import argparse
from pathlib import Path
import subprocess
import tempfile


def validate(spirv, wgsl, tint, validator):
    subprocess.run([validator, "--target-env", "vulkan1.1", spirv], check=True)
    with tempfile.TemporaryDirectory() as work:
        check = Path(work, "check.spv")
        subprocess.run([tint, "-f", "spirv", "-o", check, wgsl], check=True)
        subprocess.run([validator, "--target-env", "vulkan1.1", check], check=True)
        return check.read_bytes()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("spirv", type=Path)
    parser.add_argument("wgsl", type=Path)
    parser.add_argument("--tint", default="tint")
    parser.add_argument("--validator", default="spirv-val")
    args = parser.parse_args()
    validate(args.spirv, args.wgsl, args.tint, args.validator)
