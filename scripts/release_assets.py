# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""汇总七组内部验收，发布已消费的源码归档。复核时必须从可信运行单独取得清单摘要。"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import tarfile

PRESETS = (
    "linux-clang-release", "linux-clang-static-release",
    "linux-gcc-release", "linux-gcc-static-release",
    "windows-msvc-release", "windows-msvc-static-release", "emscripten-release",
)
MANIFEST = "release-manifest.json"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def identity(version, commit, run, attempt):
    require(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version), "版本号无效")
    require(re.fullmatch("[0-9a-f]{40}", commit), "必须使用完整提交 SHA")
    for value in (run, attempt):
        require(re.fullmatch("[1-9][0-9]*", value), "运行编号或尝试次数无效")
    return dict(version=version, commit=commit, run=run, attempt=attempt)


def check_files(directory, expected):
    actual = {p.name for p in directory.iterdir()}
    require(actual == expected, f"缺少 {expected - actual}，额外 {actual - expected}")
    for p in directory.iterdir():
        require(p.is_file() and not p.is_symlink() and p.stat().st_size, f"无效文件 {p}")


# 旧版只支持按可信清单复核原始字节。新候选始终检查包内记录。
LEGACY_MANIFEST = "0dfeca24b87dfbfa769142b872f9b2e7644847c884b9420923a05fa329dcd7ab"


def uses_granit_package(version):
    # 历史发布复核必须按原版本验证目录，不能接受两个包名任选其一。
    return tuple(map(int, version.split("."))) >= (0, 80, 0)


def uses_material_layout(version):
    return tuple(map(int, version.split("."))) >= (0, 85, 0)


def components(preset, version):
    package = "Granit" if uses_granit_package(version) else "GranitGPU"
    licenses = f"granit/share/licenses/{package}/"
    web = preset == "emscripten-release"
    windows = preset.startswith("windows-")
    shared = not web and "-static-" not in preset
    required = {
        licenses + "LICENSE", "caors/share/doc/caors/LICENSE",
        "caors/share/licenses/caors-build/LICENSE", "caors/share/licenses/caors/glm/copying.txt",
        "caors/include/caors-deps/glm/glm.hpp", "caors/lib/cmake/caors/caorsConfig.cmake",
        "caors/lib/cmake/CaorsBuild/CaorsBuildConfig.cmake",
        "granit/include/granit/gpu/device.h", "granit/include/granit/render_graph/graph.h",
        f"granit/lib/cmake/{package}/{package}Config.cmake",
    }
    for target in ("GPU", "Rendering", "Standard"):
        required.add(f"granit/lib/cmake/{package}/Granit{target}Targets.cmake")
    libraries = ("granit_gpu", "granit_render_graph", "granit_rendering", "granit_standard", "caors")
    if uses_material_layout(version):
        libraries += ("granit_material_layout",)
        required.add("granit/include/granit/standard/slang/effects.slangh")
        required.add("granit/include/granit/rendering/material_layout.h")
        for suffix in ("Config", "Targets"):
            required.add(f"granit/lib/cmake/GranitMaterialLayout/GranitMaterialLayout{suffix}.cmake")
    for name in libraries:
        root = "caors" if name == "caors" else "granit"
        dynamic = shared and name in ("caors", "granit_gpu")
        if windows:
            required.add(f"{root}/lib/{name}.lib")
            if dynamic:
                required.add(f"{root}/bin/{name}.dll")
        else:
            suffix = "so" if dynamic else "a"
            required.add(f"{root}/lib/lib{name}.{suffix}")
    if not web:
        required.update(licenses + path for path in (
            "volk/LICENSE.md", "vulkan-headers/LICENSE.md", "vulkan-headers/LICENSES/MIT.txt",
            "vulkan-headers/LICENSES/Apache-2.0.txt", "spirv-headers/LICENSE",
            "spirv-reflect/LICENSE", "spirv-reflect/COPYRIGHT"))
    return required


def validate_build(build, preset, version):
    web = preset == "emscripten-release"
    windows = preset.startswith("windows-")
    compiler = "MSVC" if "-msvc-" in preset else "GNU" if "-gcc-" in preset else "Clang"
    expected = dict(version=version, generator="Ninja", compiler=compiler,
                    system="Emscripten" if web else "Windows" if windows else "Linux",
                    backend="WEBGPU" if web else "VULKAN", pointer_bytes=4 if web else 8,
                    abi="emscripten" if web else "msvc" if windows else "itanium-elf",
                    linkage="STATIC" if web or "-static-" in preset else "SHARED")
    if web:
        require(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", build["emscripten"]), "工具链版本无效")
        expected["emscripten"] = build["emscripten"]
    require(build.keys() == expected.keys() | {"arch", "compiler_version", "dependencies"}
            and expected.items() <= build.items(), f"{preset} 工具链、ABI 或配置不符")
    require(build["arch"].lower() in ({"wasm32"} if web else {"amd64", "x86_64"})
            and re.fullmatch(r"[0-9]+(?:\.[0-9]+)+", build["compiler_version"]), "架构或编译器版本无效")
    modes = {"caors": expected["linkage"], "caors-build": "CMake", "glm": "headers"}
    if web:
        modes["emdawnwebgpu"] = "consumer-port"
    else:
        modes.update({"volk": "embedded", "Vulkan-Headers": "build-headers",
                      "SPIRV-Headers": "build-headers", "SPIRV-Reflect": "embedded"})
    pins = build["dependencies"]
    require(pins.keys() == modes.keys(), "依赖集合不符")
    for name, pin in pins.items():
        if name == "emdawnwebgpu":
            require(pin.keys() == {"version", "sha512"}
                    and re.fullmatch(r"v[0-9]+\.[0-9]+", pin["version"])
                    and re.fullmatch("[a-f0-9]{128}", pin["sha512"]), "Web Port 来源无效")
            continue
        require(pin.keys() == {"version", "sha256"}
                and re.fullmatch(r"[0-9]+(?:\.[0-9]+)+", pin["version"])
                and re.fullmatch("[a-f0-9]{64}", pin["sha256"]), f"{name} 来源无效")
    return modes


def inspect_sdk(path, preset, info, source_sha):
    # 只读归档，不在校验机器上展开链接或运行包内代码。
    files, seen, record = {}, set(), None
    with tarfile.open(path, "r:gz") as archive:
        for member in archive:
            name = member.name
            require(name not in seen and re.fullmatch(
                r"sdk\.json|(?:caors|granit)(?:/[a-zA-Z0-9_.+-]+)*", name)
                and not {".", ".."}.intersection(name.split("/")), f"重复或非法路径 {name}")
            seen.add(name)
            if member.isdir():
                continue
            if member.issym():
                require(preset.startswith("linux-") and "-static-" not in preset
                        and re.fullmatch(r"caors/lib/libcaors\.so(?:\.\d+)*", name)
                        and re.fullmatch(r"libcaors\.so(?:\.\d+)+", member.linkname),
                        f"无效链接 {name}")
                files[name] = {"link": member.linkname}
                continue
            require(member.isfile(), f"不支持的归档条目 {name}")
            with archive.extractfile(member) as stream:
                if name == "sdk.json":
                    record = json.load(stream)
                else:
                    files[name] = dict(size=member.size,
                                       sha256=hashlib.file_digest(stream, "sha256").hexdigest())
    require(record and record.keys() == {"schema", "preset", "config", "commit", "run",
                                         "attempt", "source_sha256", "build", "files"}, "缺少或无效的 SDK 清单")
    require(record["schema"] == 1 and record["preset"] == preset and record["config"] == "Release"
            and all(record[k] == info[k] for k in ("commit", "run", "attempt")), "构建身份不符")
    require(record["source_sha256"] == source_sha, "SDK 未验收同一源码包")
    require(record["files"] == files, f"{preset} 包内文件集、大小或摘要不符")
    for name, item in files.items():
        if "link" in item:
            target = "caors/lib/" + item["link"]
            require(target.startswith(name + ".") and target in files, f"断开的链接 {name}")
    for name in components(preset, info["version"]):
        require(name in files and files[name].get("size", 1) > 0, f"组件或许可证缺失 {name}")
    build = record["build"]
    modes = validate_build(build, preset, info["version"])
    if build["linkage"] == "STATIC":
        require(not any(re.search(r"\.(dll|so)(\.|$)", n) for n in files), "静态包混入动态库")
    names = ["gpu", "render_graph", "rendering", "standard", "caors", "CaorsBuild"]
    if uses_material_layout(info["version"]):
        names.append("material_layout")
    return dict(build=build, distribution=modes, components=names)


def source_name(info):
    return f"granit-{info['version']}.tar.gz"


def source_entry(path, info):
    # 0.77.0 是首个源码发布版本，保留其原始清单以支持历史复核。
    compiler = () if info["version"] == "0.77.0" else (
        "tools/shader_compiler/CMakeLists.txt", "tools/shader_compiler/main.cpp")
    layout = ()
    if uses_granit_package(info["version"]):
        compiler += ("tools/CMakeLists.txt",)
        layout = ("src/CMakeLists.txt", "cmake/packaging/install.cmake",
                  "cmake/packaging/GranitConfig.cmake.in",
                  "cmake/packaging/GranitShaderToolsConfig.cmake.in")
    # 0.85.0 及以前的公开源码只有单文件编译器。
    if tuple(map(int, info["version"].split("."))) > (0, 85, 0):
        compiler += tuple("tools/shader_compiler/" + name for name in (
            "commands.h", "compile.cpp", "standard.cpp", "inspect.cpp", "embed.cpp"))
        layout += ("src/standard/shader_programs.h", "src/formats/shader/standard_program.h")
    files = {}
    with tarfile.open(path, "r:gz") as archive:
        require(archive.pax_headers.get("comment") == info["commit"], "源码提交不符")
        for member in archive:
            name = member.name
            require(re.fullmatch(r"granit(?:/[A-Za-z0-9_.+-]+)*", name)
                    and not {".", ".."}.intersection(name.split("/")), f"非法源码路径 {name}")
            if member.isdir():
                continue
            require(member.isfile() and name not in files and
                    (name in ("granit/LICENSE", "granit/CMakeLists.txt") or
                     name.removeprefix("granit/") in compiler or
                     name.startswith(("granit/include/", "granit/cmake/", "granit/src/"))),
                    f"无效源码条目 {name}")
            with archive.extractfile(member) as stream:
                files[name] = dict(size=member.size,
                                   sha256=hashlib.file_digest(stream, "sha256").hexdigest())
    if uses_material_layout(info["version"]):
        layout += ("cmake/packaging/GranitMaterialLayoutConfig.cmake.in",
                   "src/material_layout/CMakeLists.txt", "src/material_layout/layout.cpp",
                   "include/granit/rendering/material_layout.h",
                   "include/granit/standard/slang/effects.slangh")
    for required in ("CMakeLists.txt", "LICENSE", "cmake/granit_version.cmake",
                     "include/granit/gpu/device.h", "src/gpu/CMakeLists.txt", *compiler, *layout):
        require(files.get("granit/" + required, {}).get("size"), f"源码包缺少 {required}")
    return dict(size=path.stat().st_size, sha256=digest(path), files=files)


def verify_sdk(path, manifest_path, preset, trusted):
    require(digest(manifest_path) == trusted, "清单摘要与验收运行不符")
    manifest = json.loads(manifest_path.read_bytes())
    info = identity(*(manifest[key] for key in ("version", "commit", "run", "attempt")))
    require(preset in PRESETS and path.name == f"granit-{preset}.tar.gz"
            and not path.is_symlink(), "平台或文件名不符")
    entry = manifest["validation"][preset]
    require(path.stat().st_size == entry["size"] and digest(path) == entry["sha256"], "归档摘要不符")
    sha = manifest["artifacts"][source_name(info)]["sha256"]
    require(inspect_sdk(path, preset, info, sha) == entry["sdk"], "SDK 信息不符")


def checksums(directory, manifest):
    hashes = {name: entry["sha256"] for name, entry in manifest["artifacts"].items()}
    hashes[MANIFEST] = digest(directory / MANIFEST)
    return "".join(f"{value}  {key}\n" for key, value in sorted(hashes.items())).encode()


def collect(source, directory, info):
    names = {f"sdk-{preset}-{info['attempt']}": preset for preset in PRESETS}
    folder = source / f"source-{info['attempt']}"
    require({p.name for p in source.iterdir()} == names.keys() | {folder.name}, "运行尝试或平台集合不符")
    require(not folder.is_symlink(), "不允许链接的源码目录")
    check_files(folder, {"granit-source.tar.gz"})
    source_archive = folder / "granit-source.tar.gz"
    entry = source_entry(source_archive, info)
    validation, pins = {}, {}
    for folder, preset in names.items():
        name = f"granit-{preset}.tar.gz"
        require(not (source / folder).is_symlink(), "不允许链接的制品目录")
        check_files(source / folder, {name, name + ".sha256"})
        expected = (source / folder / (name + ".sha256")).read_text("ascii").strip()
        path = source / folder / name
        require(digest(path) == expected, f"{preset} 与解包验收的归档不符")
        sdk = inspect_sdk(path, preset, info, entry["sha256"])
        for dep, pin in sdk["build"]["dependencies"].items():
            require(pins.setdefault(dep, pin) == pin, f"{dep} 跨平台来源不一致")
        validation[preset] = dict(size=path.stat().st_size, sha256=expected, sdk=sdk)
    directory.mkdir()
    target = directory / source_name(info)
    shutil.copyfile(source_archive, target)
    manifest = dict(info, artifacts={target.name: entry}, validation=validation)
    (directory / MANIFEST).write_bytes((json.dumps(manifest, indent=2) + "\n").encode())
    (directory / "SHA256SUMS").write_bytes(checksums(directory, manifest))
    verify(directory, info, digest(directory / MANIFEST))


def verify(directory, info, trusted):
    legacy = trusted == LEGACY_MANIFEST
    names = ({f"granit-{info['version']}-{preset}.tar.gz" for preset in PRESETS}
             if legacy else {source_name(info)})
    check_files(directory, names | {MANIFEST, "SHA256SUMS"})
    require(digest(directory / MANIFEST) == trusted, "清单摘要与验收运行不符")
    manifest = json.loads((directory / MANIFEST).read_bytes())
    if legacy:
        entries = {n: dict(size=(directory / n).stat().st_size, sha256=digest(directory / n))
                   for n in names}
        expected = dict(info, artifacts=entries)
    else:
        validation = manifest.get("validation", {})
        require(set(validation) == set(PRESETS), "缺少平台验收记录")
        name = source_name(info)
        # 先核对可信外部摘要，再解析下载归档。
        entry = manifest["artifacts"][name]
        path = directory / name
        require(path.stat().st_size == entry["size"] and digest(path) == entry["sha256"],
                "源码归档与验收摘要不符")
        expected = dict(info, artifacts={name: source_entry(path, info)},
                        validation=validation)
    require(manifest == expected, "来源、文件集、大小或摘要不符")
    require((directory / "SHA256SUMS").read_bytes() == checksums(directory, manifest),
            "校验文件与原始清单不符")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="operation", required=True)
    for operation in ("collect", "verify"):
        command = actions.add_parser(operation)
        if operation == "collect":
            command.add_argument("inputs", type=Path)
        command.add_argument("directory", type=Path)
        for name in ("version", "commit", "run", "attempt"):
            command.add_argument(name)
        if operation == "verify":
            command.add_argument("trusted_digest")
    single = actions.add_parser("verify-sdk")
    single.add_argument("archive", type=Path)
    single.add_argument("manifest", type=Path)
    single.add_argument("preset", choices=PRESETS)
    single.add_argument("trusted_digest")
    args = parser.parse_args()
    if args.operation == "verify-sdk":
        verify_sdk(args.archive, args.manifest, args.preset, args.trusted_digest)
        print("平台、来源、组件与包内文件校验通过")
        raise SystemExit(0)
    info = identity(args.version, args.commit, args.run, args.attempt)
    if args.operation == "collect":
        collect(args.inputs, args.directory, info)
    else:
        verify(args.directory, info, args.trusted_digest)
        print("候选身份、完整文件集和全部摘要一致")
