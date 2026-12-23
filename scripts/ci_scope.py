# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""按累计差异选择检查。重命名按删除和新增处理。"""
import hashlib
import json
from pathlib import Path
import os
import re
import subprocess
import sys

FULL = {"native", "static", "windows", "webgpu"}
VERSION_FILE = "cmake/granit_version.cmake"
VERSION_LINE = re.compile(rb'^set\(GRANIT_PROJECT_VERSION "([0-9]+\.[0-9]+\.[0-9]+)"\)$', re.M)


def version_change(base, head):
    # 只接受普通文件中唯一的版本赋值变化，其他字节和文件模式必须保持不变。
    def read(ref):
        entry = subprocess.check_output(["git", "ls-tree", ref, "--", VERSION_FILE])
        if not entry.startswith(b"100644 blob "):
            return None
        data = subprocess.check_output(["git", "show", f"{ref}:{VERSION_FILE}"])
        versions = VERSION_LINE.findall(data)
        if len(versions) == 1:
            return versions[0], VERSION_LINE.sub(b"<version>", data)

    old, new = read(base), read(head)
    if old and new and old[1] == new[1] and old[0] != new[0]:
        return new[0].decode("ascii")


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
            "cmake/granit_imgui.cmake",
            "cmake/granit_embed_shader_library.cmake", "CMakeLists.txt", "src/CMakeLists.txt",
            "cmake/packaging/install.cmake", "cmake/packaging/GranitShaderToolsConfig.cmake.in",
            "cmake/dependencies/caors_pin.cmake", "cmake/dependencies/caors_build.cmake",
            "cmake/dependencies/caors_consumer.cmake.in", "cmake/dependencies/granit.cmake",
            "tests/CMakeLists.txt",
        ):
            checks.add("desktop")
        if path.startswith(("tools/", "include/granit/standard/slang/", "src/standard/shader_programs.h",
                            "src/shader_tools/",
                            "include/granit/rendering/material_layout.h",
                            "cmake/packaging/GranitMaterialLayoutConfig.cmake.in",
                            "src/shared/reflected_entry.h", "src/shared/sampling.h",
                            "tests/support/shaders/matrix_material.h")):
            checks.add("desktop")
        if path.endswith("/progress.cpp") and path.startswith("tests/"):
            checks.update(("static", "webgpu"))
        if path.startswith(("benchmarks/", "tests/profiling/")):
            checks.add("desktop")
        if path.startswith(("src/shared/", "src/rendering/draw_list_access.h")):
            checks.update(("native", "webgpu"))
        if path == "src/formats/shader/spirv_storage.h":
            checks.add("desktop")
        elif path.startswith(("src/material_layout/", "src/formats/shader/", "include/granit/gpu/shader/")):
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


def select_diff(base, head, suite):
    base = subprocess.check_output(["git", "merge-base", base, head], text=True).strip()
    data = subprocess.check_output(
        ["git", "diff", "--no-renames", "--name-only", "-z", base, head, "--"]
    )
    paths = [os.fsdecode(p) for p in data.split(b"\0") if p]
    if suite == "auto" and VERSION_FILE in paths and all(
        p in (VERSION_FILE, "README.md", "CHANGELOG.md") or
        (p.startswith("docs/") and p.endswith(".md")) for p in paths
    ):
        version = version_change(base, head)
        if version:
            return {**select([], "auto"), "release": version}
    return select(paths, suite)


def validate(plan, results):
    if "release" in plan:
        plan = plan.copy()
        version = plan.pop("release")
        if any(plan.values()) or not isinstance(version, str) or not re.fullmatch(
            r"[0-9]+\.[0-9]+\.[0-9]+", version
        ):
            raise ValueError("轻量发布检查计划无效")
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
        print(json.dumps(select_diff(*sys.argv[2:])))
    else:
        raise SystemExit("需要 select、verify 或 policy")
