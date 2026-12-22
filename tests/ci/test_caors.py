# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""检查自有 C++ 代码的探测宏和公共头中的拥有型容器。"""

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
PLATFORM = re.compile(
    r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b[^/]*"
    r"\b(?:_WIN32|__linux__|__APPLE__|__EMSCRIPTEN__|__clang__|_MSC_VER|__GNUC__)\b"
)
OWNED = re.compile(r"\bstd::(?:string|vector|deque|list|(?:unordered_)?(?:set|map))\b")


class CaorsUsage(unittest.TestCase):
    def test_cpp_boundaries(self):
        failures = []
        for tree in ("include", "src", "tools", "examples", "tests"):
            for path in (ROOT / tree).rglob("*"):
                if path.suffix not in (".h", ".cpp", ".inc"):
                    continue
                for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                    code = line.partition("//")[0]
                    if PLATFORM.search(code) or (tree == "include" and OWNED.search(code)):
                        failures.append(f"{path.relative_to(ROOT)}:{number} {line.strip()}")
        self.assertFalse(failures, "请核对开发指南的 Caors 约定\n" + "\n".join(failures))

    def test_capability_checks(self):
        self.assertTrue(PLATFORM.search("#elif defined(__EMSCRIPTEN__)"))
        self.assertFalse(PLATFORM.search("#if defined(__EMSCRIPTEN_PTHREADS__)"))
        self.assertFalse(PLATFORM.search("#ifdef VK_USE_PLATFORM_WIN32_KHR"))
        self.assertFalse(OWNED.search("std::string_view"))
        self.assertTrue(OWNED.search("std::vector<int>"))
