# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""由同一次 Slang 编译生成两种制品。默认只核对，显式指定 --write 才更新回归基准。"""

from collections import Counter
from pathlib import Path
import argparse
import difflib
import runpy
import shlex
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor


def run(*args):
    subprocess.run(args, check=True)


def check_features(compiler, headers, temp, validator, tint, full):
    output = Path(temp, "subset.grshlib")

    def stages(path):
        result = {}
        for line in subprocess.check_output([compiler, "inspect", path], text=True).splitlines():
            if line.startswith('"'):
                _, program, target, _ = shlex.split(line)
                result[program, target] = []
            else:
                result[program, target].append(line.split("sha256=")[1])
        return result

    reference = stages(full)
    def subset(features, names, root=headers):
        deps = subprocess.check_output(
            [compiler, "standard", "--features", features, "--dependencies", "--target", "both",
             root, output, validator, tint], text=True)
        expected = {(name, target): reference[name, target]
                    for name in names for target in ("vulkan", "webgpu")}
        if stages(output) != expected or {shlex.split(line)[0] for line in deps.splitlines()} != names:
            raise RuntimeError(f"裁剪改变了阶段、程序集合或依赖 {features}")
        if output.stat().st_size >= full.stat().st_size:
            raise RuntimeError("裁剪未减小标准归档")

    def lit(mesh, fragment):
        name = mesh + "_" + fragment
        return {name, name + "_blend"}

    # 只复制所需根模块。未选中的入口和头文件均可缺失。
    root = Path(temp, "canvas-only")
    directory = Path("granit/standard/slang")
    (root / directory).mkdir(parents=True)
    for name in ("canvas_vertex.slang", "canvas_image.slang", "canvas_solid.slang"):
        (root / directory / name).write_bytes((Path(headers) / directory / name).read_bytes())
    canvas = {"canvas_vertex_canvas_solid", "canvas_vertex_canvas_image"}
    subset("canvas", canvas, root)
    subset("picking,debug", canvas | {"canvas_world_canvas_solid",
                                      "pick_vertex_canvas_solid", "masked_pick_vertex_masked_pick"})
    subset("picking,vertex-animation", {"pick_vertex_canvas_solid", "masked_pick_vertex_masked_pick",
                                        "vat_pick_vertex_canvas_solid", "vat_masked_pick_vertex_masked_pick"})
    subset("picking,skinning", {"pick_vertex_canvas_solid", "masked_pick_vertex_masked_pick",
                                 "skin_pick_vertex_canvas_solid", "skin_masked_pick_vertex_masked_pick"})
    subset("base-color", {"mesh_unlit"} | lit("mesh", "forward")
           | lit("textured_mesh", "textured_forward"))
    depth = {"mesh_depth_cast", "textured_mesh_masked_depth_cast"} | lit("mesh", "depth_ibl")
    depth |= lit("textured_mesh", "uv_depth_ibl") | lit("mapped_mesh", "mapped_depth_ibl")
    depth |= {"mesh_cube_ibl", "textured_mesh_uv_cube_ibl", "mapped_mesh_mapped_cube_ibl"}
    paths = depth | {"mesh_unlit", "mesh_cast", "textured_mesh_masked_cast"}
    for fragment in ("forward", "shadowed", "ibl", "shadow_ibl"):
        paths |= lit("textured_mesh", "uv_" + fragment)
        paths |= lit("mesh", fragment) | lit("mapped_mesh", "mapped_" + fragment)
    subset("shadow,pbr,ibl", paths)
    renderer = depth | {"textured_mesh_textured_cube_ibl"} | lit("textured_mesh", "textured_depth_ibl") | {"mesh_unlit", "mesh_cast", "textured_mesh_masked_cast",
                "sky_vertex_sky", "fullscreen_filmic"}
    subset("forward-renderer,base-color,pbr", renderer | lit("mesh", "shadow_ibl")
           | lit("textured_mesh", "uv_shadow_ibl")
           | lit("mapped_mesh", "mapped_shadow_ibl") | lit("textured_mesh", "textured_shadow_ibl"))
    saved = output.read_bytes()
    for features in ("", "unknown", "canvas,", "forward,,pbr"):
        bad = subprocess.run([compiler, "standard", "--features", features, "--target", "vulkan",
                              headers, output, validator], capture_output=True)
        if bad.returncode != 1 or output.read_bytes() != saved:
            raise RuntimeError("无效功能请求未被拒绝或覆盖了旧归档")


def build_single_targets(compiler, headers, temp, validator, tint):
    for target in ("vulkan", "webgpu"):
        out = Path(temp, target)
        tools = [validator] if target == "vulkan" else [validator, tint]
        run(compiler, "standard", "--target", target, headers, out / "standard.grshlib", *tools)
        if set(out.iterdir()) != {out / "standard.grshlib"}:
            raise RuntimeError("单目标构建写出额外文件")


def check_library(compiler, headers, temp, validator, tint, single):
    archive = Path(temp, "standard.grshlib")
    # 解析头中的实际字节，与归档直接对照。
    embedded = Path(temp, "standard.h").read_text("utf8")
    if "#include <granit/" in embedded:
        raise RuntimeError("嵌入头不应依赖运行库或宿主工具")
    data = embedded.split("bytes[] = {", 1)[1].split("};", 1)[0]
    if bytes(int(x) for x in data.split(",") if x.strip()) != archive.read_bytes():
        raise RuntimeError("嵌入头与文件不一致")

    # 临时文件由调用方持有，成功替换和失败清理都要保留它。
    folder = Path(temp, "embed")
    folder.mkdir()
    header = folder / "archive.h"
    sentinel = folder / "archive.h.tmp"
    sentinel.write_bytes(b"keep")
    header.write_bytes(b"old")
    run(compiler, "embed", archive, header)
    if header.read_text("utf8") != embedded or sentinel.read_bytes() != b"keep":
        raise RuntimeError("嵌入头替换影响了相邻文件")
    run(compiler, "embed", archive, header, "--namespace", "app::shaders::terrain")
    named = embedded.replace("namespace standard_shaders {", "namespace app::shaders::terrain {")
    if named == embedded or header.read_text("utf8") != named:
        raise RuntimeError("自定义命名空间改变了嵌入内容")
    for ns in ("", "::a", "a::", "a::::b", "a:b", "2d", "a::class", "a-b", "std", "a__b",
               "a { } //"):
        failed = subprocess.run([compiler, "embed", archive, header, "--namespace", ns],
                                capture_output=True)
        if failed.returncode != 1 or header.read_text("utf8") != named:
            raise RuntimeError(f"非法命名空间 {ns!r} 未被拒绝或破坏了旧输出")
    original = archive.read_bytes()
    for destination in (archive, folder / "blocked"):
        if destination != archive:
            destination.mkdir()
        result = subprocess.run([compiler, "embed", archive, destination], capture_output=True)
        if result.returncode != 1 or archive.read_bytes() != original:
            raise RuntimeError("嵌入头覆盖了输入或未报告输出失败")
    if set(folder.iterdir()) != {header, sentinel, folder / "blocked"}:
        raise RuntimeError("失败后遗留临时输出")

    def programs(path):
        index = subprocess.check_output([compiler, "inspect", path])
        return [line for line in index.splitlines() if line.startswith(b'"standard" ')]

    stats = subprocess.check_output([compiler, "inspect", "--stats", archive], text=True).splitlines()
    if len(stats) != 3 or any(not line.startswith(f"{target} programs=118 stages=59 code=")
                               for line, target in zip(stats, ("vulkan", "webgpu"))):
        raise RuntimeError(f"标准库共享阶段计数错误 {stats}")
    code = sum(int(line.split("code=")[1]) for line in stats[:2])
    size = archive.stat().st_size
    if not 0 < code < size or stats[2] != f"archive bytes={size} code={code} metadata={size-code}":
        raise RuntimeError(f"归档字节统计错误 {stats}")
    check_features(compiler, headers, temp, validator, tint, archive)
    both = programs(archive)
    if len(both) != 236:
        raise RuntimeError("双目标程序数量错误")
    for target in ("unknown", "webgpu"):
        out = Path(temp, "rejected", target)
        result = subprocess.run(
            [compiler, "standard", "--target", target, headers, out / "standard.grshlib", validator],
            capture_output=True,
        )
        if result.returncode != 1 or (out / "standard.grshlib").exists():
            raise RuntimeError(f"未拒绝未知目标或缺少 Tint 的请求 {target}")
    single.result()
    for target in ("vulkan", "webgpu"):
        out = Path(temp, target)
        entries = programs(out / "standard.grshlib")
        if len(entries) != 118 or entries != [p for p in both if target.encode() in p]:
            raise RuntimeError(f"{target} 裁剪结果错误")


def check_custom(compiler, source, temp, validator, tint, optimizer):
    for command in ([], ["compile"], ["standard"], ["inspect"], ["embed"]):
        help_text = subprocess.check_output([compiler, *command, "--help"])
        if b"--help" not in help_text:
            raise RuntimeError(f"缺少命令帮助 {command}")
    out = Path(temp, "custom.grshlib")
    cmd = [compiler, "compile", "--dependencies", "--target", "both", source, out,
           validator, tint, "demo", "draw"]
    stages = ["--vertex", "triangle.slang", "main", "--fragment", "sample.slang", "main"]
    deps = subprocess.check_output(cmd + stages, text=True)
    if sorted(shlex.split(line)[1] for line in deps.splitlines()) != [
        "color.slangh", "sample.slang", "triangle.slang"
    ]:
        raise RuntimeError("自定义程序依赖与实际引用不一致")
    index = subprocess.check_output([compiler, "inspect", out])
    if (index.count(b'"demo" "draw"') != 2 or index.count(b"  vertex ") != 2
            or index.count(b"  fragment ") != 2):
        raise RuntimeError("自定义图形程序缺少目标或阶段")
    saved = out.read_bytes()
    for opt in ("relative", str(Path(temp, "missing-spirv-opt").resolve())):
        failed = subprocess.run(cmd[:3] + ["--spirv-opt", opt] + cmd[3:] + stages,
                                capture_output=True)
        if failed.returncode != 1 or out.read_bytes() != saved:
            raise RuntimeError("优化器无效时未失败或覆盖了旧归档")
    if optimizer:
        run(*cmd[:3], "--spirv-opt", optimizer, *cmd[3:], *stages)
        optimized = subprocess.check_output([compiler, "inspect", out])
        # 编号可随原生载荷变化，WGSL 内容摘要必须保持一致。
        def web_digests(result):
            web = False
            for line in result.splitlines():
                if line.startswith(b'"'):
                    web = b" webgpu " in line
                elif web:
                    yield line.split(b"sha256=")[1]
        if (b'"demo" "draw" vulkan' not in optimized
                or list(web_digests(index)) != list(web_digests(optimized))):
            raise RuntimeError("优化丢失原生程序或改变了 WGSL")
    # 同一模块还声明了未选择的片元入口，必须严格按命令中的配对构建。
    module = Path(temp, "named")
    module.mkdir()
    (module / "multi.slang").write_text("""
[shader("vertex")] float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i,0,0,1); }
[shader("fragment")] float4 red() : SV_Target { return float4(1,0,0,1); }
[shader("fragment")] float4 blue() : SV_Target { return float4(0,0,1,1); }
""", encoding="utf8")
    run(compiler, "compile", "--target", "webgpu", module, out, validator, tint,
        "demo", "named", "--vertex", "multi.slang", "vs", "--fragment", "multi.slang", "blue")
    index = subprocess.check_output([compiler, "inspect", out])
    if (b'"demo" "named" webgpu' not in index or b'  vertex "" "vs"' not in index
            or b'  fragment "" "blue"' not in index or b'"red"' in index or b"vulkan" in index):
        raise RuntimeError("同一模块中的入口选择错误")
    saved = out.read_bytes()
    for invalid in (stages[:-1] + ["missing"], stages[:3], ["--compute", "../empty.slang", "main"],
                    stages + ["--compute", "empty.slang", "main"], stages + ["--unknown"],
                    stages + ["--dependencies"], stages + ["--target", "vulkan"]):
        failed = subprocess.run(cmd + invalid, capture_output=True)
        if failed.returncode != 1 or out.read_bytes() != saved:
            raise RuntimeError("非法请求未失败或覆盖了旧程序")
    run(compiler, "compile", "--target", "vulkan", source, out, validator,
        "demo", "task", "--compute", "empty.slang", "main")
    index = subprocess.check_output([compiler, "inspect", out])
    if b'"demo" "task" vulkan' not in index or b"webgpu" in index or b"  compute " not in index:
        raise RuntimeError("单目标计算程序不匹配")
    named = Path(temp, "named output.grshlib")
    run(compiler, "compile", "--input", source, "--output", named, "--target", "vulkan",
        "--spirv-val", validator, "demo", "task", "--compute", "empty.slang", "main")
    if named.read_bytes() != out.read_bytes():
        raise RuntimeError("命名选项与位置参数产物不同")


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
    parser.add_argument("--spirv-opt", type=Path)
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
    with tempfile.TemporaryDirectory() as temp, ThreadPoolExecutor(max_workers=1) as worker:
        # 独立目录的单目标构建可与双目标构建重叠，比较前必须检查后台结果。
        single = None
        if not args.output_dir and not args.write:
            single = worker.submit(build_single_targets, sys.argv[6], headers, temp, validator, tint)
        archive = Path(temp, "standard.grshlib")
        deps = subprocess.check_output(
            [sys.argv[6], "standard", "--dependencies", "--target", "both", headers, archive,
             validator, tint],
            text=True,
        )
        run(sys.argv[6], "embed", archive, Path(temp, "standard.h"))
        run(host, "--standard-stages", temp)
        if single is not None:
            check_library(sys.argv[6], headers, temp, validator, tint, single)
            check_custom(sys.argv[6], source, temp, validator, tint, args.spirv_opt)
        reload_header = Path(temp, "reload.h")
        run(host, "--reload", validator, tint, reload_header)
        encoded = Path(temp, "standard.h").read_bytes() + b"\n" + reload_header.read_bytes()
        # 依赖计数包含两个根模块。共享阶段在多个组合中只写出一份代码。
        expected = {
            "mapped_mesh_mapped_ibl": 10,
            "mapped_mesh_mapped_forward": 9,
            "mapped_mesh_mapped_forward_blend": 9,
            "mapped_mesh_mapped_shadowed": 10,
            "mapped_mesh_mapped_shadowed_blend": 10,
            "mapped_mesh_mapped_ibl_blend": 10,
            "mapped_mesh_mapped_shadow_ibl": 11,
            "mapped_mesh_mapped_shadow_ibl_blend": 11,
            "mesh_forward": 7,
            "mesh_forward_blend": 7,
            "mesh_shadowed": 8,
            "mesh_shadowed_blend": 8,
            "mesh_ibl": 9,
            "mesh_ibl_blend": 9,
            "mesh_shadow_ibl": 10,
            "mesh_shadow_ibl_blend": 10,
            "mesh_cast": 4,
            "textured_mesh_masked_cast": 7,
            "masked_pick_vertex_masked_pick": 6,
            "mesh_unlit": 4,
            "sky_vertex_sky": 4,
            "fullscreen_filmic": 3,
            "fullscreen_fxaa": 2,
            "fullscreen_encode_srgb": 3,
            "canvas_vertex_canvas_image": 2,
            "canvas_vertex_canvas_solid": 2,
            "canvas_world_canvas_solid": 2,
            "pick_vertex_canvas_solid": 3,
        }
        expected.update({name.replace("mapped_mesh_mapped_", "textured_mesh_uv_"): count
                         for name, count in expected.items() if name.startswith("mapped_")})
        expected.update({name.replace("mapped_", "textured_"): count
                         for name, count in expected.items() if name.startswith("mapped_")})
        expected.update({name.replace("shadow_ibl", "depth_ibl"): count
                         for name, count in expected.items() if "shadow_ibl" in name})
        expected.update({name.replace("depth_ibl", "cube_ibl"): count
                         for name, count in expected.items() if name.endswith("depth_ibl")})
        expected["mesh_depth_cast"] = 4
        expected["textured_mesh_masked_depth_cast"] = 7
        for name, count in list(expected.items()):
            if name.endswith("_blend") or name == "mesh_unlit":
                continue
            if name.startswith(("mesh_", "mapped_mesh_", "textured_mesh_",
                                "pick_vertex_", "masked_pick_vertex_")):
                skin = {"mesh_depth_cast": "cast_depth_cast",
                        "textured_mesh_masked_depth_cast": "masked_cast_masked_depth_cast",
                        "mesh_cast": "cast_cast",
                        "textured_mesh_masked_cast": "masked_cast_masked_cast"}.get(name, name)
                expected["skin_" + skin] = count + 1
                expected["vat_" + skin] = count + 1
        actual = Counter(shlex.split(line)[0] for line in deps.splitlines())
        if actual != expected:
            sys.exit(f"标准 Program 依赖变化 {actual}")
        for ext in ("spv", "wgsl"):
            if len(list(Path(temp).glob(f"*.{ext}"))) != 79:
                sys.exit(f"标准库应输出 79 个 {ext} 入口")
        run(host, source, headers, temp)
        for name in (
            "vat_mesh", "vat_textured_mesh", "vat_mapped_mesh", "vat_pick_vertex",
            "vat_masked_pick_vertex", "vat_cast", "vat_masked_cast",
            "skin_mesh", "skin_textured_mesh", "skin_mapped_mesh", "skin_pick_vertex",
            "skin_masked_pick_vertex", "skin_cast", "skin_masked_cast",
            "masked_pick", "masked_pick_vertex", "masked_cast",
            "triangle", "pick_vertex", "canvas_world", "canvas_vertex", "canvas_image",
            "canvas_solid", "fullscreen", "fxaa", "encode_srgb", "filmic", "mapped_mesh", "mapped_ibl",
            "depth_cast",
            "masked_depth_cast",
            "depth_ibl",
            "cube_ibl",
            "depth_ibl_blend",
            "textured_depth_ibl",
            "textured_cube_ibl",
            "textured_depth_ibl_blend",
            "uv_depth_ibl",
            "uv_cube_ibl",
            "uv_depth_ibl_blend",
            "mapped_depth_ibl",
            "mapped_cube_ibl",
            "mapped_depth_ibl_blend",
            "textured_forward",
            "textured_forward_blend",
            "textured_ibl",
            "textured_ibl_blend",
            "textured_mesh",
            "textured_shadow_ibl",
            "textured_shadow_ibl_blend",
            "textured_shadowed",
            "textured_shadowed_blend",
            "uv_ibl",
            "uv_forward",
            "uv_forward_blend",
            "uv_shadowed",
            "uv_shadowed_blend",
            "uv_ibl_blend",
            "uv_shadow_ibl",
            "uv_shadow_ibl_blend",
            "mapped_forward",
            "mapped_forward_blend",
            "mapped_shadowed",
            "mapped_shadowed_blend",
            "mapped_ibl_blend",
            "mapped_shadow_ibl",
            "mapped_shadow_ibl_blend", "mesh", "forward",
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
