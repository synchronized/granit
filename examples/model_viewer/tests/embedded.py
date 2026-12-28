# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""用同一份离线样例验证 GLB 内嵌图像以及损坏输入。"""
import base64
import json
import shutil
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def rectangle(width=3, height=2, pixels=bytes(24)):
    def block(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    stride = width * 4
    rows = b"".join(b"\0" + pixels[i:i + stride] for i in range(0, len(pixels), stride))
    return (b"\x89PNG\r\n\x1a\n" + block(b"IHDR", header)
            + block(b"IDAT", zlib.compress(rows)) + block(b"IEND", b""))


def check_mips(executable, output):
    black, white = bytes(4), bytes([255] * 4)
    # 同图同时请求颜色、数据、法线。黑白平均在线性空间编码为 188，法线相消回退正 Z。
    pair = bytes([188, 188, 188, 128, 128, 128, 128, 128, 128, 128, 255, 128])
    # 5 → 2 的中间白色纹素两边各占 1/5，第二级仍保持相同灰度。
    odd = bytes([124, 124, 124, 51]) * 3 + bytes([51] * 4) * 3 + bytes([54, 54, 54, 51]) * 3
    strip = black * 2 + white + black * 2
    for w, h, pixels, expected in [(1, 1, white, b""), (2, 1, black + white, pair),
                                   (5, 1, strip, odd), (1, 5, strip, odd)]:
        output.write_bytes(rectangle(w, h, pixels))
        result = subprocess.run([executable, "--mips", output], capture_output=True,
                                check=True, timeout=30)
        if result.stdout.strip() != expected.hex().encode():
            raise RuntimeError(f"缩小结果不符 {w}x{h} {result.stdout!r}")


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


def external_buffers(executable, source, folder):
    scene = json.loads(source.read_text(encoding="utf-8"))
    data = (source.parent / scene["buffers"][0]["uri"]).read_bytes()
    for image in scene["images"]:
        shutil.copy(source.parent / image["uri"], folder)
    # 将索引和顶点拆成独立请求，同时验证 URI 解码和短读拒绝。
    views = scene["bufferViews"]
    split = views[1]["byteOffset"]
    for view in views[1:]:
        view["buffer"] = 1
        view["byteOffset"] -= split
    scene["buffers"] = [dict(uri="indices.bin", byteLength=split),
                        dict(uri="mesh%20data.bin", byteLength=len(data) - split)]
    (folder / "indices.bin").write_bytes(data[:split])
    model = folder / "split.gltf"
    model.write_text(json.dumps(scene), encoding="utf-8")
    vertices = folder / "mesh data.bin"

    def check(expected):
        result = subprocess.run([executable, "--check", model], capture_output=True, timeout=30)
        if result.returncode != expected:
            raise RuntimeError(f"外部缓冲读取异常 {result.returncode} {result.stderr!r}")

    check(1)
    vertices.write_bytes(data[split:-1])
    check(1)
    vertices.write_bytes(data[split:])
    check(0)
    scene["buffers"][1]["uri"] = "data:application/octet-stream;base64," + (
        base64.b64encode(data[split:]).decode("ascii"))
    model.write_text(json.dumps(scene), encoding="utf-8")
    check(0)


def run(executable, source, output, damage="", samplers=False, material=None, live=False):
    scene = json.loads(source.read_text(encoding="utf-8"))
    if material:
        attrs = scene["meshes"][0]["primitives"][0]["attributes"]
        if damage != "TEXCOORD_1":
            attrs["TEXCOORD_1"] = attrs["TEXCOORD_0"]
        mat = scene["materials"][0]
        mat.update(alphaMode=material, alphaCutoff=.25, doubleSided=True)
        transform = dict(offset=[.25, .5], rotation=.75, scale=[2, 3], texCoord=1)
        if live and material == "MASK":
            # 双面网格背面也可能遮住前面的孔洞。固定在透明纹素中心，整件模型应露出天空。
            transform.update(scale=[0, 0], rotation=0)
        scene["extensionsUsed"] = scene["extensionsRequired"] = ["KHR_texture_transform"]
        pbr = mat["pbrMetallicRoughness"]
        pbr["baseColorTexture"].update(texCoord=0, extensions={"KHR_texture_transform": transform})
        pbr["baseColorFactor"] = [1, 1, 1, .75]
        if damage == "TEXCOORD_0":
            transform["texCoord"] = 2
        if damage == "normalTexture":
            mat["normalTexture"] = dict(index=1, texCoord=1)
        if damage == "alphaCutoff":
            mat["alphaCutoff"] = 2
        if damage == "glTF":
            scene["extensionsRequired"] = ["EXAMPLE_unknown"]
    buffer = scene["buffers"][0]
    data = bytearray((source.parent / buffer.pop("uri")).read_bytes())
    if material and not live and not damage:
        # 独立存储 UV1，防止把 UV0 读两次也能通过导入检查。
        count = scene["accessors"][attrs["TEXCOORD_0"]]["count"]
        data.extend(bytes(-len(data) % 4))
        scene["bufferViews"].append(dict(buffer=0, byteOffset=len(data), byteLength=count * 8))
        attrs["TEXCOORD_1"] = len(scene["accessors"])
        scene["accessors"].append(dict(bufferView=len(scene["bufferViews"]) - 1,
                                       componentType=5126, count=count, type="VEC2"))
        data.extend(struct.pack("<ff", .125, .875) * count)
    for index, image in enumerate(scene["images"]):
        data.extend(bytes(-len(data) % 4))
        png = (source.parent / image.pop("uri")).read_bytes()
        if index == 0 and live and material == "MASK":
            png = rectangle(2, 1, bytes([255, 255, 255, 0, 255, 64, 32, 255]))
        if index == 0 and not live:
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
    if material:
        mode = "--" + material if live else "--check-material"
    result = subprocess.run([executable, mode, output], check=False, capture_output=True, timeout=30)
    if live and b"viewer-material-ok" not in result.stdout:
        raise RuntimeError(f"{material} 渲染未完成 {result.stderr!r}")
    if material and damage and damage.encode() not in result.stderr:
        raise RuntimeError(f"缺少材质诊断 {damage}: {result.stderr!r}")
    if not material and not damage and not samplers and b"decoded 3 x 2" not in result.stdout:
        raise RuntimeError("未保留非方形贴图的尺寸")
    if damage in ("minFilter", "magFilter", "wrapS", "wrapT") and damage.encode() not in result.stderr:
        raise RuntimeError(f"缺少采样器错误诊断 {damage}")
    if result.returncode != int(bool(damage)):
        raise RuntimeError(f"GLB {material} {damage}: {result.returncode} {result.stderr!r}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        if "--live" in sys.argv:
            for alpha in ("MASK", "BLEND"):
                run(sys.argv[1], Path(sys.argv[2]), Path(tmp) / "model.glb", material=alpha, live=True)
            sys.exit(0)
        for error in ("", "TEXCOORD_0", "TEXCOORD_1", "alphaCutoff", "normalTexture", "glTF"):
            run(sys.argv[1], Path(sys.argv[2]), Path(tmp) / "model.glb", error, material="MASK")
        external_buffers(sys.argv[1], Path(sys.argv[2]), Path(tmp))
        check_mips(sys.argv[1], Path(tmp) / "mips.png")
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
