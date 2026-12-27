# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""用同一份离线样例验证 GLB 内嵌图像以及损坏输入。"""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def rectangle():
    def block(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    header = struct.pack(">IIBBBBB", 3, 2, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + block(b"IHDR", header)
            + block(b"IDAT", zlib.compress(bytes(2 * (1 + 3 * 4)))) + block(b"IEND", b""))


def chunk(kind, data, pad):
    data += pad * (-len(data) % 4)
    return struct.pack("<I4s", len(data), kind) + data


def sampler_cases(scene):
    # 所有部件共用一张图，末两项分别省略过滤字段和整个采样器。
    wrap = [10497, 33071, 33648]
    scene["samplers"] = [
        dict(minFilter=value, magFilter=9729 - i % 2, wrapS=wrap[i % 3], wrapT=wrap[(i + 1) % 3])
        for i, value in enumerate([9728, 9729, 9984, 9985, 9986, 9987])
    ] + [{}]
    scene["textures"] = [dict(source=0, sampler=i) for i in range(7)] + [dict(source=0)]
    scene["materials"] = [
        dict(pbrMetallicRoughness=dict(baseColorTexture=dict(index=i))) for i in range(8)
    ]
    mesh = scene["meshes"][0]
    mesh["primitives"] = [dict(mesh["primitives"][0], material=i) for i in range(8)]


def run(executable, source, output, damage="", samplers=False):
    scene = json.loads(source.read_text(encoding="utf-8"))
    buffer = scene["buffers"][0]
    data = bytearray((source.parent / buffer.pop("uri")).read_bytes())
    for index, image in enumerate(scene["images"]):
        data.extend(bytes(-len(data) % 4))
        png = (source.parent / image.pop("uri")).read_bytes()
        if index == 0:
            png = rectangle()
        image.update(bufferView=len(scene["bufferViews"]), mimeType="image/png")
        scene["bufferViews"].append(dict(buffer=0, byteOffset=len(data), byteLength=len(png)))
        data.extend(bytes(len(png)) if damage == "image" else png)
    if damage == "uv":
        del scene["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_0"]
    if samplers:
        sampler_cases(scene)
    if damage in ("minFilter", "magFilter", "wrapS", "wrapT"):
        scene["samplers"][0][damage] = 9984 if damage == "magFilter" else 1234
    buffer["byteLength"] = len(data)
    body = chunk(b"JSON", json.dumps(scene).encode(), b" ") + chunk(b"BIN\0", data, b"\0")
    output.write_bytes(struct.pack("<4sII", b"glTF", 2, len(body) + 12) + body)
    mode = "--check-samplers" if samplers else "--check"
    result = subprocess.run([executable, mode, output], check=False, capture_output=True, timeout=30)
    if not damage and not samplers and b"decoded 3 x 2" not in result.stdout:
        raise RuntimeError("未保留非方形贴图的尺寸")
    if damage in ("minFilter", "magFilter", "wrapS", "wrapT") and damage.encode() not in result.stderr:
        raise RuntimeError(f"缺少采样器错误诊断 {damage}")
    if result.returncode != int(bool(damage)):
        raise RuntimeError(f"GLB {damage}: {result.returncode}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(sys.argv[1], Path(sys.argv[2]), Path(tmp) / "model.glb", samplers=True)
        for error in ("", "image", "uv", "minFilter", "magFilter", "wrapS", "wrapT"):
            run(sys.argv[1], Path(sys.argv[2]), Path(tmp) / "model.glb", error)
        hdr = Path(tmp) / "test.hdr"
        hdr.write_bytes(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n"
                        + bytes([128, 64, 32, 130]) * 4 + bytes([64, 32, 16, 130]) * 4)
        subprocess.run([sys.argv[1], "--hdr", hdr], check=True)
        invalid = Path(sys.argv[2]).parent / "Suzanne_BaseColor.png"
        if subprocess.run([sys.argv[1], "--hdr", invalid], check=False).returncode != 1:
            raise RuntimeError("未拒绝非 HDR 输入")
