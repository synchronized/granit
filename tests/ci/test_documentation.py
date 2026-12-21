# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""核对仓库 Markdown 中的本地标题链接和 CMake 预设。"""
import json
from pathlib import Path
import re
import unittest
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[2]


def prose(text):
    fence = None
    for line in text.splitlines():
        marker = re.match(r"^ {0,3}(`{3,}|~{3,})", line)
        if fence:
            if marker and marker[1].startswith(fence):
                fence = None
        elif marker:
            fence = marker[1]
        else:
            yield line


def headings(text):
    names = set()
    for line in prose(text):
        title = re.match(r"^#{1,6}\s+(.+)", line)
        if not title:
            continue
        label = re.sub(r"\[([^]]+)\]\([^)]+\)", r"\1", title[1].strip())
        base = re.sub(r"[^\w -]", "", label.lower()).replace(" ", "-")
        name = base
        index = 0
        while name in names:
            index += 1
            name = f"{base}-{index}"
        names.add(name)
    return names


def broken_anchors(files):
    ids = {path: headings(text) for path, text in files.items()}
    for path, text in files.items():
        for line in prose(text):
            for link, fragment in re.findall(r"\]\(([^#\s)]*)#([^)\s]+)\)", line):
                if link and (not link.endswith(".md") or "://" in link):
                    continue
                target = (path.parent / unquote(link)).resolve() if link else path
                if unquote(fragment) not in ids.get(target, set()):
                    yield f"{path}: {link}#{fragment}"


def broken_presets(text, presets):
    for tool, build, name in re.findall(r"\b(cmake|ctest)( --build)? --preset ([\w.-]+)", text):
        kind = "test" if tool == "ctest" else "build" if build else "configure"
        if name not in presets[kind + "Presets"]:
            yield f"{kind}: {name}"


class Documentation(unittest.TestCase):
    def test_repository(self):
        paths = [ROOT / name for name in ("README.md", "DOCUMENTATION_GUIDE.md", "CHANGELOG.md")]
        paths.append(ROOT / "cmake/README.md")
        paths.extend((ROOT / "docs").rglob("*.md"))
        paths.extend((ROOT / "examples").glob("*/README.md"))
        files = {p: p.read_text(encoding="utf8") for p in paths}
        data = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf8"))
        presets = {k: {p["name"] for p in data[k] if not p.get("hidden")}
                   for k in ("configurePresets", "buildPresets", "testPresets")}
        errors = list(broken_anchors(files))
        for path, text in files.items():
            if path.relative_to(ROOT).parts[:2] in (("docs", "records"), ("docs", "versions")):
                continue
            errors.extend(f"{path}: {err}" for err in broken_presets(text, presets))
        self.assertFalse(errors, "\n".join(errors))

    def test_preset_pairs(self):
        data = json.loads((ROOT / "CMakePresets.json").read_bytes())
        names = {p["name"] for p in data["configurePresets"] if not p.get("hidden")}
        for kind in ("buildPresets", "testPresets"):
            with self.subTest(kind=kind):
                pairs = {p["name"]: p["configurePreset"] for p in data[kind] if not p.get("hidden")}
                self.assertEqual(pairs, {name: name for name in names})

    def test_local_links(self):
        doc = ROOT / "docs/test.md"
        text = ("# API 使用\n## API 使用\n[重复](#api-使用-1)\n"
                "[外部](https://example.com/a.md#b)\n[目标](sub/x.md#标题)\n"
                "```sh\n# 不存在\n```\n[错误](#不存在)")
        files = {doc: text, doc.parent / "sub/x.md": "# 标题"}
        self.assertEqual(list(broken_anchors(files)), [f"{doc}: #不存在"])

    def test_wrong_preset_kind(self):
        presets = {"configurePresets": {"dev"}, "buildPresets": set()}
        text = "cmake --preset dev\ncmake --build --preset dev"
        self.assertEqual(list(broken_presets(text, presets)), ["build: dev"])
