# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""核对本次原生构建中全部 Catch2 契约用例都被 CTest 恰好选中一次。"""
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET


def cases(command):
    data = subprocess.check_output([*command, "--list-tests", "--reporter", "xml"])
    return Counter(case.findtext("Name") for case in ET.fromstring(data).findall("TestCase"))


def check(directory):
    data = subprocess.check_output(["ctest", "--test-dir", directory, "--show-only=json-v1"])
    commands = [t["command"] for t in json.loads(data)["tests"]
                if Path(t["command"][0]).stem == "granit_gpu_contract"]
    if not commands:
        raise ValueError("缺少契约测试注册")
    all_cases = cases(commands[0][:1])
    selected = Counter()
    for command in commands:
        group = cases(command)
        if not group:
            raise ValueError(f"空测试组 {command}")
        selected.update(group)
    if all_cases != selected:
        raise ValueError(f"未选中 {all_cases - selected}，重复 {selected - all_cases}")
    print(f"已核对 {len(all_cases)} 个契约用例，分为 {len(commands)} 组")


if __name__ == "__main__":
    check(sys.argv[1])
