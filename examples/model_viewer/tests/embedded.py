# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""用同一份离线样例验证 GLB 内嵌图像以及损坏输入。"""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def chunk(kind, data, pad):
    data += pad * (-len(data) % 4)
    return struct.pack("<I4s", len(data), kind) + data


def run(executable, source, output, damage):
    scene = json.loads(source.read_text(encoding="utf-8"))
    buffer = scene["buffers"][0]
    data = bytearray((source.parent / buffer.pop("uri")).read_bytes())
    for image in scene["images"]:
        data.extend(bytes(-len(data) % 4))
        png = (source.parent / image.pop("uri")).read_bytes()
        image.update(bufferView=len(scene["bufferViews"]), mimeType="image/png")
        scene["bufferViews"].append(dict(buffer=0, byteOffset=len(data), byteLength=len(png)))
        data.extend(bytes(len(png)) if damage == "image" else png)
    if damage == "uv":
        del scene["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_0"]
    buffer["byteLength"] = len(data)
    body = chunk(b"JSON", json.dumps(scene).encode(), b" ") + chunk(b"BIN\0", data, b"\0")
    output.write_bytes(struct.pack("<4sII", b"glTF", 2, len(body) + 12) + body)
    result = subprocess.run([executable, "--check", output], check=False)
    if result.returncode != int(bool(damage)):
        raise RuntimeError(f"GLB {damage}: {result.returncode}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        for error in ("", "image", "uv"):
            run(sys.argv[1], Path(sys.argv[2]), Path(tmp) / "model.glb", error)
        hdr = Path(tmp) / "test.hdr"
        hdr.write_bytes(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n"
                        + bytes([128, 64, 32, 130]) * 4 + bytes([64, 32, 16, 130]) * 4)
        subprocess.run([sys.argv[1], "--hdr", hdr], check=True)
        invalid = Path(sys.argv[2]).parent / "Suzanne_BaseColor.png"
        if subprocess.run([sys.argv[1], "--hdr", invalid], check=False).returncode != 1:
            raise RuntimeError("未拒绝非 HDR 输入")
