# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""由同一次 Slang 编译生成两种制品。默认只核对，显式指定 --write 才更新回归基准。"""

from pathlib import Path
import argparse
import runpy
import struct
import subprocess
import sys
import tempfile


def run(*args):
    subprocess.run(args, check=True)


def check_library(compiler, headers, temp, validator, tint):
    archive = Path(temp, "standard.grshlib")
    embedded = Path(temp, "embedded.h")
    run(compiler, "embed", archive, embedded)
    if embedded.read_bytes() != Path(temp, "standard.h").read_bytes():
        raise RuntimeError("嵌入头与文件不一致")

    def programs(path):
        index = subprocess.check_output([compiler, "inspect", path])
        return [line for line in index.splitlines() if line.startswith(b'"standard" ')]

    both = programs(archive)
    if len(both) != 36:
        raise RuntimeError("双目标程序数量错误")
    for target in ("vulkan", "webgpu"):
        out = Path(temp, target)
        tools = [validator] if target == "vulkan" else [validator, tint]
        run(compiler, "build-library", "--target", target, headers, out, *tools)
        if set(out.iterdir()) != {out / "standard.grshlib"}:
            raise RuntimeError("单目标构建写出额外文件")
        entries = programs(out / "standard.grshlib")
        if len(entries) != 18 or entries != [p for p in both if target.encode() in p]:
            raise RuntimeError(f"{target} 裁剪结果错误")


def locations(path):
    # spirv-val 已验证指令边界。只比较带 Location 的输入和输出，排除内建变量。
    data = path.read_bytes()
    words = struct.unpack(f"<{len(data) // 4}I", data)
    slots, storage = {}, {}
    i = 5
    while i < len(words):
        op, size = words[i] & 0xffff, words[i] >> 16
        if op == 71 and words[i + 2] == 30:  # OpDecorate Location
            slots[words[i + 1]] = words[i + 3]
        elif op == 59:  # OpVariable
            storage[words[i + 2]] = words[i + 3]
        i += size
    return sorted((storage[k], v) for k, v in slots.items() if storage.get(k) in (1, 3))


def emit(name, spv, wgsl):
    words = [f"0x{w:08x}u" for (w,) in struct.iter_unpack("<I", spv.read_bytes())]
    lines = [f"inline constexpr std::uint32_t {name}_words[] = {{"]
    for start in range(0, len(words), 7):
        lines.append("  " + ", ".join(words[start:start + 7]) + ",")
    lines.append("};")
    # MSVC 限制单个字符串字面量的长度。按 UTF-8 字节分段，保留原始换行。
    chunks = []
    chunk = ""
    for line in wgsl.read_text("utf8").splitlines(keepends=True):
        if len(line.encode()) > 16000:
            raise ValueError(f"{name} 的 WGSL 单行过长")
        if len((chunk + line).encode()) > 16000:
            chunks.append(chunk)
            chunk = ""
        chunk += line
    chunks.append(chunk)
    literals = '\n'.join(f'R"wgsl({part})wgsl"' for part in chunks)
    lines.append(f'inline constexpr char {name}_text[] = {literals};')
    return "\n".join(lines)


def publish(target, data):
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as staging:
        pending = Path(staging, target.name)
        pending.write_bytes(data)
        pending.replace(target)


def main():
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--output", type=Path)
    parser.add_argument("--encoded-output", type=Path)
    args = parser.parse_args(sys.argv[7:])
    if args.encoded_output and (
        not args.output or args.output.resolve() == args.encoded_output.resolve()
    ):
        parser.error("编码制品需要独立的输出文件和 --output")
    host, tint, validator = sys.argv[1:4]
    validate = runpy.run_path(sys.argv[4])["validate"]
    headers = Path(sys.argv[5])
    source = Path(__file__).resolve().parent
    fixture = source.parent / "support/shaders/portable.h"
    if args.encoded_output and args.encoded_output.resolve() == fixture.resolve():
        parser.error("编码制品不能覆盖源码基准")
    parts = ["// SPDX-License-Identifier: MIT\n// Copyright (c) 2026 Granit contributors",
             "#pragma once\n#include <cstdint>\n#include <granit/gpu/shader_library.h>",
             "// 由 tests/shader_tools/portable.py 生成。只在宿主机更新。\n"
             "// clang-format off\nnamespace portable {\nnamespace gpu = granit::gpu;"]
    with tempfile.TemporaryDirectory() as temp:
        run(sys.argv[6], headers, temp, validator, tint)
        if not args.output and not args.write:
            check_library(sys.argv[6], headers, temp, validator, tint)
        reload_header = Path(temp, "reload.h")
        run(host, "--reload", validator, tint, reload_header)
        encoded = Path(temp, "standard.h").read_bytes() + b"\n" + reload_header.read_bytes()
        # 依赖计数包含两个根模块。共享阶段在多个组合中只写出一份代码。
        expected = {
            "mesh_forward": 5,
            "mesh_forward_blend": 5,
            "mesh_shadowed": 6,
            "mesh_shadowed_blend": 6,
            "mesh_ibl": 7,
            "mesh_ibl_blend": 7,
            "mesh_shadow_ibl": 8,
            "mesh_shadow_ibl_blend": 8,
            "mesh_cast": 2,
            "mesh_unlit": 3,
            "sky_vertex_sky": 3,
            "fullscreen_filmic": 2,
            "fullscreen_fxaa": 2,
            "fullscreen_encode_srgb": 2,
            "canvas_vertex_canvas_image": 2,
            "canvas_vertex_canvas_solid": 2,
            "canvas_world_canvas_solid": 2,
            "pick_vertex_canvas_solid": 2,
        }
        manifest = Path(temp, "dependencies.txt").read_text("utf8").splitlines()
        actual = {key: int(count) for key, count in (line.split() for line in manifest)}
        if actual != expected:
            sys.exit(f"标准 Program 依赖变化 {actual}")
        for ext in ("spv", "wgsl"):
            if len(list(Path(temp).glob(f"*.{ext}"))) != 22:
                sys.exit(f"标准库应输出 22 个 {ext} 入口")
        run(host, source, headers, temp)
        for name in (
            "triangle", "pick_vertex", "canvas_world", "canvas_vertex", "canvas_image",
            "canvas_solid", "fullscreen", "fxaa", "encode_srgb", "filmic", "mesh", "forward",
            "forward_blend", "shadowed_blend", "ibl_blend", "shadow_ibl_blend", "cast",
            "sky_vertex", "sky", "ibl", "shadow_ibl", "shadowed", "distant", "sample",
            "sample_moved", "mask_color", "mask_depth", "mask_shadow", "mask_probe", "unlit",
            "lit", "custom", "empty", "mixed", "strides", "unsupported", "dynamic",
        ):
            spv = Path(temp, name + ".spv")
            wgsl = spv.with_suffix(".wgsl")
            back = spv.with_suffix(".rt.spv")
            back.write_bytes(validate(spv, wgsl, tint, validator))
            if locations(spv) != locations(back):
                sys.exit(f"{name} 输入输出槽位不一致 {locations(spv)} / {locations(back)}")
            if name not in ("mixed", "strides", "unsupported"):
                parts.append(emit(name, spv, wgsl))
        # 变体只验证实际双端编译，不写入固定回归基准。
        for i in range(8):
            variant = Path(temp, f"leaf_{i}.spv")
            validate(variant, variant.with_suffix(".wgsl"), tint, validator)
        run(host, "--compare", temp)
        parts.append(Path(temp, "interfaces.h").read_text("utf8").rstrip())
        # 输入验证通过后让 Tint 启动失败，既有交付文件仍须可用。
        saved = wgsl.read_bytes()
        try:
            validate(spv, wgsl, Path(temp, "missing-tint"), validator)
        except FileNotFoundError:
            pass
        else:
            sys.exit("缺失 Tint 时未报告失败")
        if wgsl.read_bytes() != saved:
            sys.exit("校验失败时覆盖了既有 WGSL")
    parts.append("} // namespace portable\n// clang-format on\n")
    data = "\n\n".join(parts).encode()
    if args.write or args.output:
        target = args.output or fixture
        if args.output and target.resolve() == fixture.resolve():
            parser.error("更新源码基准需要 --write")
        # 编译、校验和反射比对全部成功后才替换目标文件。
        publish(target, data)
        if args.encoded_output:
            publish(args.encoded_output, encoded)
    elif fixture.read_bytes() != data:
        sys.exit("回归基准与工具输出不一致，请检查工具版本和源码差异")


if __name__ == "__main__":
    main()
