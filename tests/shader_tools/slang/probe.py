# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""仅供 v0.59 验证。接受交接包中的 validation/slang，输出到独立构建目录。"""
import argparse
import json
from pathlib import Path
import re
import struct
import subprocess


def run(*args, fail=False):
    result = subprocess.run(args, capture_output=True, text=True, errors="replace")
    if (result.returncode != 0) != fail:
        raise RuntimeError(f"{args}\n{result.stderr}")
    return result.stderr if fail else result.stdout


def check(condition, message):
    if not condition:
        raise ValueError(message)


def compile_pair(root, out, source, entry, stage, flags=()):
    key = "_".join((entry, *flags)).replace("=", "_")
    single = entry == "meshSingleVS"
    base = out / key
    for target in ("spirv", "wgsl"):
        binary = base.with_suffix("." + target)
        reflection = Path(str(binary) + ".json")
        deps = Path(str(binary) + ".d")
        options = ["-profile", "spirv_1_3", "-fvk-use-entrypoint-name"] if target == "spirv" else []
        run("slangc", root / source, "-I", root, "-entry", entry, "-target", target, *options,
            *("-D" + flag for flag in flags), "-reflection-json", reflection,
            "-depfile", deps, "-o", binary)
        layout = json.loads(reflection.read_bytes())
        entries = layout["entryPoints"]
        if entry == "meshVS" or single:
            params = {p["name"]: p for p in layout["parameters"]}
            for name, group, field, count in (("currentView", 0, "elementType", 4),
                                              ("batchObjects", 3, "resultType", 5)):
                param = params[name]
                binding = param["binding"]
                expected = (0, 1) if single and group == 3 else (group, 0)
                check((binding.get("space", 0), binding["index"]) == expected, reflection)
                fields = param["type"][field]["fields"]
                check([(f["binding"]["offset"], f["binding"]["size"]) for f in fields]
                      == [(16 * i, 16) for i in range(count)], reflection)
        if entry == "shadeFS":
            # 与消费者的两组同名字段逐项核对，避免只看像素漏掉布局变化。
            params = {p["name"]: p for p in layout["parameters"]}
            check(set(params) == {"light", "surface"}, reflection)
            for name, group in (("light", 1), ("surface", 2)):
                param = params[name]
                slot = param["binding"]
                check((slot["space"], slot["index"]) == (group, 0), reflection)
                check(param["type"]["kind"] == "constantBuffer", reflection)
                fields = param["type"]["elementType"]["fields"]
                check([(f["name"], f["binding"]["offset"], f["binding"]["size"])
                       for f in fields] == [("color", 0, 16)], reflection)
        check([(e["name"], e["stage"]) for e in entries] == [(entry, stage)], reflection)
        if str(source).startswith("mesh/"):
            depfile = deps.read_text("utf8")
            for name in ("adapter.slang", "legacy.hlsli", "meshapi.slang"):
                check(name in depfile, f"{deps} 缺少 {name}")
        if target == "spirv":
            run("spirv-val", "--target-env", "vulkan1.1", binary)
            code = run("spirv-dis", binary)
            check(re.search(r'OpEntryPoint .* "' + entry + '"', code), binary)
            if entry == "meshVS" or single:
                check("ArrayStride 80" in code, binary)
                if single:
                    check("DescriptorSet 3" not in code and "BaseInstance" not in code, binary)
                else:
                    check("DescriptorSet 3" in code, binary)
            data = binary.read_bytes()
            words = struct.unpack(f"<{len(data)//4}I", data)
        else:
            text = binary.read_text("utf8")
            check("fn " + entry + "(" in text, binary)
            if entry == "meshVS" or single:
                check(("@group(3)" in text) != single and "@group(0)" in text, binary)
            if source == "leaf.slang" and stage == "fragment":
                check(("discard" in text) == ("ALPHA_TEST" in flags), binary)
    return key, words, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixtures", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--host", required=True, type=Path, help="宿主 host_contract 路径")
    parser.add_argument("--tint", default="tint", help="WGSL 回译工具路径")
    parser.add_argument("--adapt-mesh", action="store_true", help="在构建目录生成 Mesh 对照输入")
    parser.add_argument("--version", default="2026.24.1", help="指定对照实验的 slangc 版本")
    args = parser.parse_args()
    root, out = args.fixtures, args.out
    out.mkdir(parents=True, exist_ok=True)
    header = out / "cases.h"
    header.unlink(missing_ok=True)
    inputs = out / "probe_inputs.inc"
    inputs.unlink(missing_ok=True)
    tool = subprocess.run(["slangc", "-version"], check=True, capture_output=True, text=True)
    version = (tool.stdout + tool.stderr).strip()
    check(version == args.version, f"需要 slangc {args.version}，当前为 {version}")
    print(f"slangc {version}")
    cases = []
    def add(*args):
        cases.append(compile_pair(root, out, *args))

    add("triangle.slang", "vs_main", "vertex")
    add("triangle.slang", "fs_main", "fragment")

    def mesh_input(single):
        if not single and not args.adapt_mesh:
            return root
        folder = out / ("single" if single else "control") / "mesh"
        folder.mkdir(parents=True, exist_ok=True)
        for name in ("legacy.hlsli", "adapter.slang", "meshapi.slang"):
            src = root / "mesh" / name
            dest = folder / name
            check(src.resolve() != dest.resolve(), dest)
            content = src.read_text("utf8")
            if name == "legacy.hlsli" and args.adapt_mesh:
                content = content.replace(" : POSITION;", ";", 1)
            if name == "adapter.slang":
                content = content.replace("SV_InstanceID", "SV_VulkanInstanceID")
                if single:
                    content = content.replace("meshVS(", "meshSingleVS(")
            if name == "meshapi.slang" and single:
                content = content.replace("binding(0, 3)", "binding(1, 0)")
            dest.write_text(content, encoding="utf8")
        return folder.parent

    mesh = mesh_input(False)
    for entry, stage in (("meshVS", "vertex"), ("meshFS", "fragment")):
        cases.append(compile_pair(mesh, out, "mesh/adapter.slang", entry, stage))
    cases.append(compile_pair(mesh_input(True), out, "mesh/adapter.slang", "meshSingleVS", "vertex"))
    for program in ("color", "depth", "shadow"):
        for clip in (False, True):
            for detail in (0, 1) if program == "color" else (0,):
                flags = [program.upper() + "_PASS"]
                if clip:
                    flags.append("ALPHA_TEST")
                if program == "color":
                    flags.append(f"DETAIL={detail}")
                add("leaf.slang", "leafVS", "vertex", flags)
                add("leaf.slang", program + "FS", "fragment", flags)
    for entry in ("ref_clip", "ref_detail"):
        add("values.slang", entry, "fragment")
    add(Path(__file__).resolve().with_name("opacity.slang"), "opacityVS", "vertex")
    add(Path(__file__).resolve().with_name("material.slang"), "shadeFS", "fragment")
    error = run("slangc", root / "leaf.slang", "-entry", "leafVS", "-target", "spirv",
                "-o", out / "invalid.spv", fail=True)
    check("leaf.slang" in error and "Missing program selection" in error, error)
    # 保留 slangc 的原始输出，单独交给底层适配器。绘制程序只查询已加载的库。
    lines = ['#include "probe_entries.h"', "#ifdef __EMSCRIPTEN__"]
    for key, _, text in cases:
        lines.append(f'constexpr std::string_view {key}_data = R"wg({text})wg";')
    lines.append("#else")
    for key, words, _ in cases:
        lines.append(f'constexpr std::uint32_t {key}_data[] = {{' +
                     ",".join(map(str, words)) + "};")
    lines.extend(["#endif", "auto artifacts() {", "  return std::array{"])
    for key, _, _ in cases:
        lines.append(f'    gpu::shader_artifact{{"{key}", code({key}_data), '
                     f'gpu::shader_reflection::create({key}_entries).value()}},')
    lines.extend(["  };", "}"])
    for entry, _, _ in cases:
        back = out / f"{entry}.rt.spv"
        run(args.tint, "-f", "spirv", "-o", back, out / f"{entry}.wgsl")
        run("spirv-val", "--target-env", "vulkan1.1", back)
    run(args.host, "--probe", out, *(key for key, _, _ in cases))
    inputs.write_text("\n".join(lines) + "\n", encoding="utf8")
    lines = ["#pragma once", "const auto library = probe_library();"]
    for key, _, _ in cases:
        lines.append(f'const auto {key} = library.find("{key}")->code;')
    lines.extend(["const gpu::shader_code modules[] = {",
                  ",".join(key for key, _, _ in cases), "};"])
    (out / "mesh.html").write_bytes(Path(__file__).with_name("mesh.html").read_bytes())
    header.write_text("\n".join(lines) + "\n", encoding="utf8")
    print(f"{len(cases)} stage pairs, leaf 4+2+2, negative diagnostic OK")


if __name__ == "__main__":
    main()
