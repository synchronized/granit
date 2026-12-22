# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""按累计差异选择检查。重命名按删除和新增处理。"""
import hashlib
import json
from pathlib import Path
import os
import subprocess
import sys

FULL = {"native", "static", "windows", "webgpu"}


def classify(paths):
    checks = set()
    for path in paths:
        # 文档作业已经执行这两个入口。混合改动仍逐文件累加平台检查。
        if path in ("README.md", "CHANGELOG.md", "DOCUMENTATION_GUIDE.md", "cmake/README.md",
                    "tests/cmake/check_documentation.cmake", "tests/ci/test_documentation.py") or (
            path.startswith("docs/") and path.endswith(".md")
        ) or (
            path.startswith("examples/") and path.count("/") == 2 and path.endswith("/README.md")
        ):
            continue
        if path.startswith(("src/gpu/backends/webgpu/", "tests/web/")) or path == ".github/workflows/emscripten.yml":
            checks.add("webgpu")
        elif path.startswith(("examples/", "tests/shader_tools/", "tests/packaging/imgui/", "scripts/check_desktop",
                              "scripts/check_wayland", "src/integrations/")):
            checks.add("desktop")
        elif path.startswith(("include/", "cmake/", "tests/packaging/", "tests/cmake/")) or (
            path.endswith("CMakeLists.txt") or path == "CMakePresets.json"
        ):
            checks.update(FULL)
        elif path.startswith((".github/", "scripts/")):
            checks.update(FULL)
        elif path.startswith(("src/", "tests/")):
            checks.add("unit")
            if path.startswith(("src/gpu/", "tests/unit/gpu/")) and not path.startswith("src/gpu/backends/vulkan/"):
                checks.add("webgpu")
        elif path.startswith((".agent-spec/", ".agents/")) or path == "AGENTS.md":
            continue
        else:
            checks.update(("native", "webgpu"))
        # 常规平台构建未启用宿主编译器和示例，保留原检查并追加实际消费路径。
        if path.startswith(("include/granit/integrations/", "cmake/dependencies/integrations",
                            "include/granit/shader_tools/", "cmake/toolchain/")) or path in (
            "cmake/dependencies/slang.cmake", "cmake/dependencies/spirv.cmake",
            "cmake/granit_imgui.cmake", "CMakeLists.txt", "src/CMakeLists.txt",
            "cmake/packaging/install.cmake", "cmake/packaging/GranitShaderToolsConfig.cmake.in",
            "cmake/dependencies/caors_pin.cmake", "cmake/dependencies/caors_build.cmake",
            "cmake/dependencies/caors_consumer.cmake.in", "cmake/dependencies/granit.cmake",
            "tests/CMakeLists.txt",
        ):
            checks.add("desktop")
        if path.startswith(("tools/", "include/granit/standard/slang/",
                            "src/shader_tools/")):
            checks.add("desktop")
        if path.endswith("/progress.cpp") and path.startswith("tests/"):
            checks.update(("static", "webgpu"))
        if path.startswith(("benchmarks/", "tests/profiling/")):
            checks.add("desktop")
        if path.startswith(("src/shared/", "src/rendering/draw_list_access.h")):
            checks.update(("native", "webgpu"))
        if path == "src/formats/shader/spirv_storage.h":
            checks.add("desktop")
        elif path.startswith(("src/formats/shader/", "include/granit/gpu/shader/")):
            checks.update(FULL)
            checks.add("desktop")
        if path.startswith(("tests/backends/common/", "tests/backends/internal/",
                            "tests/regression/", "tests/stress/",
                            "tests/support/drive.h", "tests/assets/shaders/", "benchmarks/rendering.cpp")):
            checks.update(FULL)
            checks.add("desktop")
        if path.startswith("tests/support/shaders/"):
            checks.update(FULL)
        if path.startswith(("src/shader_tools/", "tests/shader_tools/")):
            checks.add("native")
    return checks


def select(paths, suite):
    manual = {"documentation": set(), "headers": FULL, "core": {"native"}, "webgpu": {"webgpu"}}
    checks = classify(paths) if suite == "auto" else manual[suite]
    return {
        "native": bool(checks & {"unit", "native", "desktop"}),
        "unit": "unit" in checks and not checks & {"native", "desktop"},
        "static": "static" in checks,
        "windows": "windows" in checks,
        "webgpu": "webgpu" in checks,
        "desktop": "desktop" in checks,
    }


def validate(plan, results):
    if set(plan) != {"native", "unit", "static", "windows", "webgpu", "desktop"} or not all(
        type(value) is bool for value in plan.values()
    ):
        raise ValueError("检查计划缺失或格式无效")
    for job in ("classify", "documentation", "native", "static", "windows", "webgpu"):
        expected = "success" if plan.get(job, True) else "skipped"
        if results.get("webgpu-compile" if job == "webgpu" else job, {}).get("result") != expected:
            raise ValueError(f"{job} 未达到预期状态 {expected}")


if __name__ == "__main__":
    if sys.argv[1] == "policy":
        files = json.loads(Path(".agent-spec/lock.json").read_bytes())["files"]
        for path, expected in files.items():
            if hashlib.sha256(Path(path).read_bytes()).hexdigest() != expected:
                raise ValueError(f"工程规范与锁文件不一致 {path}")
    elif sys.argv[1] == "verify":
        validate(json.loads(os.environ["PLAN"]), json.loads(os.environ["RESULTS"]))
    elif sys.argv[1] == "select":
        base, head, suite = sys.argv[2:]
        data = subprocess.check_output(
            ["git", "diff", "--no-renames", "--name-only", "-z", f"{base}...{head}", "--"]
        )
        paths = [os.fsdecode(p) for p in data.split(b"\0") if p]
        print(json.dumps(select(paths, suite)))
    else:
        raise SystemExit("需要 select、verify 或 policy")
