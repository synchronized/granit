# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""汇总已验收的安装归档。复核时必须从可信运行单独取得清单摘要。"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil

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


def inventory(directory, info):
    result = {}
    for preset in PRESETS:
        name = f"granit-{info['version']}-{preset}.tar.gz"
        path = directory / name
        result[name] = {"size": path.stat().st_size, "sha256": digest(path)}
    return result


def checksums(directory, manifest):
    hashes = {name: entry["sha256"] for name, entry in manifest["artifacts"].items()}
    hashes[MANIFEST] = digest(directory / MANIFEST)
    return "".join(f"{value}  {key}\n" for key, value in sorted(hashes.items())).encode()


def collect(source, directory, info):
    names = {f"sdk-{preset}-{info['attempt']}": preset for preset in PRESETS}
    require({p.name for p in source.iterdir()} == names.keys(), "运行尝试或平台集合不符")
    directory.mkdir()
    for folder, preset in names.items():
        name = f"granit-{preset}.tar.gz"
        require(not (source / folder).is_symlink(), "不允许链接的制品目录")
        check_files(source / folder, {name, name + ".sha256"})
        expected = (source / folder / (name + ".sha256")).read_text("ascii").strip()
        target = directory / f"granit-{info['version']}-{preset}.tar.gz"
        shutil.copyfile(source / folder / name, target)
        require(digest(target) == expected, f"{preset} 与解包验收的归档不符")
    manifest = dict(info, artifacts=inventory(directory, info))
    (directory / MANIFEST).write_bytes((json.dumps(manifest, indent=2) + "\n").encode())
    (directory / "SHA256SUMS").write_bytes(checksums(directory, manifest))
    verify(directory, info, digest(directory / MANIFEST))


def verify(directory, info, trusted):
    names = {f"granit-{info['version']}-{preset}.tar.gz" for preset in PRESETS}
    check_files(directory, names | {MANIFEST, "SHA256SUMS"})
    require(digest(directory / MANIFEST) == trusted, "清单摘要与验收运行不符")
    manifest = json.loads((directory / MANIFEST).read_bytes())
    require(manifest == dict(info, artifacts=inventory(directory, info)), "来源、大小或摘要不符")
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
    args = parser.parse_args()
    info = identity(args.version, args.commit, args.run, args.attempt)
    if args.operation == "collect":
        collect(args.inputs, args.directory, info)
    else:
        verify(args.directory, info, args.trusted_digest)
        print("候选身份、完整文件集和全部摘要一致")
