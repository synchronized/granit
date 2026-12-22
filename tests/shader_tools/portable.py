# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""由同一次 Slang 编译生成两种制品。默认只核对，显式指定 --write 才更新回归基准。"""

from pathlib import Path
import argparse
import difflib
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
    for target in ("unknown", "webgpu"):
        out = Path(temp, "rejected", target)
        result = subprocess.run(
            [compiler, "build-library", "--target", target, headers, out, validator],
            capture_output=True,
        )
        if result.returncode != 1 or (out / "standard.grshlib").exists():
            raise RuntimeError(f"未拒绝未知目标或缺少 Tint 的请求 {target}")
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


def report_difference(compiler, expected, actual):
    # 目录按摘要排序。按程序与阶段对齐，避免一个变化导致后续编号全部错位。
    def stages(path):
        data = path.read_bytes()
        table = 32 + struct.unpack_from("<Q", data, 24)[0]
        first = struct.unpack_from("<Q", data, table)[0]
        offsets = [n for (n,) in struct.iter_unpack("<Q", data[table:first])]
        offsets.append(len(data))
        result = {}
        for line in subprocess.check_output([compiler, "inspect", path]).splitlines():
            if line.startswith(b'"'):
                program = line
            elif b" sha256=" in line:
                label, number = line.split(b" sha256=")[0].rsplit(b" #", 1)
                start, end = offsets[int(number):int(number) + 2]
                result[program + label] = data[start:end]
        return result

    before, after = stages(expected), stages(actual)
    for key in sorted(before.keys() | after.keys()):
        a, b = before.get(key, b""), after.get(key, b"")
        if a == b:
            continue
        pos = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
        print(f"{key!r} 长度 {len(a)} -> {len(b)}，首处差异 {pos}", file=sys.stderr)
        # 阶段长度字段可能先变化，额外报告 SPIR-V 内部的指令差异。
        magic = struct.pack("<I", 0x07230203)
        if magic in a and magic in b:
            def words(data):
                code = data[data.index(magic):-32]
                return struct.unpack(f"<{len(code) // 4}I", code)

            left, right = words(a), words(b)
            changes = difflib.SequenceMatcher(None, left, right, autojunk=False)
            for op, i, j, k, n in changes.get_opcodes():
                if op != "equal":
                    print(f"SPIR-V word {i}: {left[i:min(j, i+16)]} -> {right[k:min(n, k+16)]}",
                          file=sys.stderr)
                    if i >= 5:
                        break
        else:
            for data in (a, b):
                print(repr(data[max(0, pos - 24):pos + 48]), file=sys.stderr)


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
    mode.add_argument("--output-dir", type=Path)
    args = parser.parse_args(sys.argv[7:])
    host, tint, validator = sys.argv[1:4]
    validate = runpy.run_path(sys.argv[4])["validate"]
    headers = Path(sys.argv[5])
    source = Path(__file__).resolve().parent
    baseline = source.parent / "assets/shaders"
    archives = ("standard.grshlib", "test.grshlib")
    if args.output_dir and args.output_dir.resolve() == baseline.resolve():
        parser.error("更新源码基准需要 --write")
    with tempfile.TemporaryDirectory() as temp:
        run(sys.argv[6], headers, temp, validator, tint)
        if not args.output_dir and not args.write:
            check_library(sys.argv[6], headers, temp, validator, tint)
        reload_header = Path(temp, "reload.h")
        run(host, "--reload", validator, tint, reload_header)
        encoded = Path(temp, "standard.h").read_bytes() + b"\n" + reload_header.read_bytes()
        # 依赖计数包含两个根模块。共享阶段在多个组合中只写出一份代码。
        expected = {
            "mesh_forward": 6,
            "mesh_forward_blend": 6,
            "mesh_shadowed": 7,
            "mesh_shadowed_blend": 7,
            "mesh_ibl": 8,
            "mesh_ibl_blend": 8,
            "mesh_shadow_ibl": 9,
            "mesh_shadow_ibl_blend": 9,
            "mesh_cast": 2,
            "mesh_unlit": 3,
            "sky_vertex_sky": 3,
            "fullscreen_filmic": 3,
            "fullscreen_fxaa": 2,
            "fullscreen_encode_srgb": 3,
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
            "sky_vertex", "sky", "ibl", "shadow_ibl", "shadowed", "distant", "mirrored_slope", "sample", "sample_views",
            "sample_moved", "mask_color", "mask_depth", "mask_shadow", "mask_probe", "unlit",
            "lit", "custom", "empty", "mixed", "strides", "unsupported", "dynamic",
        ):
            spv = Path(temp, name + ".spv")
            wgsl = spv.with_suffix(".wgsl")
            back = spv.with_suffix(".rt.spv")
            back.write_bytes(validate(spv, wgsl, tint, validator))
            if locations(spv) != locations(back):
                sys.exit(f"{name} 输入输出槽位不一致 {locations(spv)} / {locations(back)}")
        # 变体只验证实际双端编译，不写入固定回归基准。
        for i in range(8):
            variant = Path(temp, f"leaf_{i}.spv")
            validate(variant, variant.with_suffix(".wgsl"), tint, validator)
        run(host, "--compare", temp)
        fixtures = Path(temp, "test.grshlib")
        run(host, "--fixtures", source, headers, validator, tint, fixtures)
        encoded += Path(temp, "sampling.h").read_bytes()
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
        # 编译、校验和反射比对全部成功后才替换目标文件。
        for name in archives:
            data = Path(temp, name).read_bytes()
            if args.output_dir or args.write:
                publish((args.output_dir or baseline) / name, data)
            elif (baseline / name).read_bytes() != data:
                report_difference(sys.argv[6], baseline / name, Path(temp, name))
                sys.exit(f"{name} 与工具输出不一致，请检查工具版本和源码差异")
        if args.output_dir:
            publish(args.output_dir / "standard.h", encoded)


if __name__ == "__main__":
    main()
