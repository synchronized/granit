# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""逐进程保留独立轮次。校验统计口径，不比较机器之间的性能。"""

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import platform
import subprocess


def verify(line):
    phase, *fields = line.split()
    data = dict(item.split("=", 1) for item in fields)
    values = sorted(int(x) for x in data["samples_ns"].split(","))
    count = len(values)
    if count != 101 or int(data["n"]) != count or values[0] < 0 or int(data["warmup"]) != 8:
        raise ValueError(f"{phase} 样本数、预热次数或耗时无效")
    for p in (50, 95, 99):
        rank = (count * p + 99) // 100
        if Decimal(data[f"p{p}_us"]) * 1000 != values[rank - 1]:
            raise ValueError(f"{phase} P{p} 与原始数据不符")
    return phase, data.get("payload")


def verify_bindings(lines):
    # 只校验观察结果完整、计数合法。未来复用绑定时，变化次数可以低于样本数。
    for scenario in ("mapped.repeat", "mapped.shared", "mapped.replace"):
        records = [line for line in lines if line.startswith(scenario + " ")]
        if len(records) != 1:
            raise ValueError(f"{scenario} 缺少或重复绑定统计")
        fields = dict(item.split("=", 1) for item in records[0].split()[1:])
        if int(fields.get("n", -1)) != 101 or any(
                not 0 <= int(fields.get(key, -1)) <= 101
                for key in ("changed_groups", "changed_layouts")):
            raise ValueError(f"{scenario} 绑定统计超出样本范围")


def verify_batch(lines):
    if lines.count("material-batch-ok") != 1:
        raise ValueError("批量场景未正常排空")
    for scene, limit in (("shared", 1), ("distinct", 64), ("rebuild", 64), ("partial", 4)):
        name = f"batch.{scene}"
        rows = [line for line in lines if line.startswith(name + " changed_groups=")]
        if len(rows) != 1 or not 0 <= int(rows[0].split("=")[1]) <= 101 * limit:
            raise ValueError(f"{scene} 绑定统计异常")
        for phase in ("prepare", "to_publish"):
            if sum(line.startswith(f"{name}.{phase} ") for line in lines) != 1:
                raise ValueError(f"{scene} 缺少或重复计时区间")


def collect(binary, output, rounds, sdk, driver):
    if rounds < 2:
        raise ValueError("至少需要两个独立轮次")
    binary = binary.resolve(strict=True)
    batch = binary.with_name("material_batch" + binary.suffix)
    metadata = dict(batch_sha256=hashlib.sha256(batch.read_bytes()).hexdigest(),
                    os=platform.platform(), machine=platform.machine(), sdk=sdk,
                    driver=driver, binary_sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
                    rounds=rounds)
    # 不覆盖历史基线。先落盘再核对，即使失败也保留现场。
    output.mkdir(parents=True)
    (output / "environment.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    for index in range(1, rounds + 1):
        for module, expected in (("graph", 4), ("material", 11), ("scene", 4), ("transfer", 11),
                                 ("forward", 6), ("skin", 10), ("batch", 8)):
            log = output / f"{index}-{module}.log"
            with log.open("wb") as stream:
                command = [batch] if module == "batch" else [binary, module]
                subprocess.run(command, cwd=binary.parent, stdout=stream,
                               stderr=subprocess.STDOUT, timeout=120, check=True)
            lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
            if module == "material":
                verify_bindings(lines)
            if module == "batch":
                verify_batch(lines)
            keys = [verify(line) for line in lines if " samples_ns=" in line]
            if module == "skin":
                for name, _ in keys:
                    prefix = name + " caors_allocations_p50="
                    counts = [line[len(prefix):] for line in lines if line.startswith(prefix)]
                    if len(counts) != 1 or int(counts[0]) < 0:
                        raise ValueError(f"{name} 缺少或重复分配统计")
            if len(keys) != expected or len(set(keys)) != expected:
                raise ValueError(f"{log} 缺少或重复计时区间")
            print(f"{log} 通过，{len(keys)} 组")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--sdk", required=True, help="实际 SDK 提交、依赖与配置")
    parser.add_argument("--driver", required=True, help="设备与驱动，未知时显式注明")
    args = parser.parse_args()
    collect(args.binary, args.output, args.rounds, args.sdk, args.driver)
