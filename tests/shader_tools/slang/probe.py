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


def bindings(out, entry, target):
    # 此探针只允许连续 float4 记录。组、槽位、阶段和字段布局从目标反射读取。
    path = out / f"{entry}.{target}.json"
    layout = json.loads(path.read_bytes())
    stage = layout["entryPoints"][0]["stage"]
    slots, members = [], []
    for param in layout["parameters"]:
        slot, ty = param["binding"], param["type"]
        group, index = slot.get("space", 0), slot["index"]
        if ty["kind"] == "constantBuffer":
            kind, record = "uniform_buffer", ty["elementType"]
        else:
            check(ty.get("baseShape") == "structuredBuffer" and
                  ty.get("access", "read") == "read", path)
            kind, record = "read_only_storage", ty["resultType"]
        size = 0
        for field in record["fields"]:
            desc, loc = field["type"], field["binding"]
            check(desc["kind"] == "vector" and desc["elementCount"] == 4 and
                  desc["elementType"]["scalarType"] == "float32" and
                  loc["offset"] == size and loc["size"] == 16, path)
            if stage == "fragment":
                members.append(f'{{"{field["name"]}",{group},{index},{size},16,16}}')
            size += loc["size"]
        slots.append(f"{{{group},{index},gpu::binding_kind::{kind},gpu::shader_stage::{stage},{size}}}")
    lines = [f"constexpr gpu::shader_binding {entry}_bindings[] = {{" + ",".join(sorted(slots)) + "};"]
    if members:
        lines.append(f"constexpr gpu::shader_member {entry}_fields[] = {{" +
                     ",".join(sorted(members)) + "};")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixtures", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--adapt-mesh", action="store_true", help="在构建目录生成 Mesh 对照输入")
    parser.add_argument("--version", default="2026.24.1", help="指定对照实验的 slangc 版本")
    args = parser.parse_args()
    root, out = args.fixtures, args.out
    out.mkdir(parents=True, exist_ok=True)
    header = out / "cases.h"
    header.unlink(missing_ok=True)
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
    lines = ["#pragma once", "#ifdef __EMSCRIPTEN__"]
    for key, _, text in cases:
        lines.append(f'constexpr auto {key} = gpu::shader_code::wgsl(R"wg({text})wg");')
    lines.append("#else")
    for key, words, _ in cases:
        lines.append(f'constexpr std::uint32_t {key}_data[] = {{' +
                     ",".join(map(str, words)) + "};")
        lines.append(f'constexpr auto {key} = gpu::shader_code::validated_spirv({key}_data);')
    lines.extend(["#endif", "const gpu::shader_code modules[] = {",
                  ",".join(key for key, _, _ in cases), "};"])
    for entry in ("meshVS", "shadeFS"):
        interface = bindings(out, entry, "spirv")
        check(interface == bindings(out, entry, "wgsl"), f"{entry} 双目标布局不一致")
        lines.extend(interface)
    (out / "mesh.html").write_bytes(Path(__file__).with_name("mesh.html").read_bytes())
    header.write_text("\n".join(lines) + "\n", encoding="utf8")
    print(f"{len(cases)} stage pairs, leaf 4+2+2, negative diagnostic OK")


if __name__ == "__main__":
    main()
