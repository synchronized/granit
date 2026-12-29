<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 发布三角形场景并检查相机可见性

本课与[下一课](forward.md)共用 [forward_rendering.cpp](../../examples/headless/forward_rendering.cpp)。
按[无窗口示例说明](../../examples/headless/README.md)先构建并运行 `granit_forward_rendering`。
若独立构建中只有前两个目标，请配置配套的 `standard.h` 并重新生成构建目录。

## 1. 从顶点数据找到三角形

从 `triangle` 函数开始。三个顶点都在 Z 为 0 的平面上，每个顶点包含位置和法线。
对照 `vertices`、`streams` 和 `attrs`，确认每个顶点的步长是 24 字节，
位置从偏移 0 开始，法线从偏移 12 开始。

`geometry_upload_request::begin` 复制三个顶点和布局。
`co_await std::move(upload)` 等待上传完成，随后用 `completed` 取得几何。
`mesh::create(d, geo)` 使用全部顶点，唯一图元引用第 0 个材质槽。接下来要让这个槽有可用的材质。

## 2. 将材质交给场景

找到 `surface::apply(mat, ...)`。一次编辑写入基色等参数。`prepare(d)` 产生候选，
`co_await std::move(pending)` 等待候选就绪。`mat.publish` 成功后，
用 `mat.current(d)` 取得材质快照并放进 `obj.materials`。

返回 `render`，找到 `snapshot::create(objects)`。它复制这组对象，生成相机可观察的
独立快照 `source`。本例只渲染一次，无需保留可更新的场景。

## 3. 把相机移到三角形背后

找到 `view.consume(source, camera, {128, 128})` 的成功检查。在它之后、启动
`renderer.begin` 之前临时添加以下两行。这里提前结束 `render`，仍由宿主排空设备。
这次只检查场景和视图，所以不会打印图像回读长度。

```cpp
std::printf("scene %zu visible %zu\n", source.objects().size(), view.objects().visible().size());
co_return;
```

1. 重新构建并运行，预期为 `scene 1 visible 1`。相机位于 `{0, 0, 2}`，默认朝负 Z 看。
2. 把 `camera.eye` 改成 `{0, 0, -2}`，方向保持不变。再次构建并运行，
   预期为 `scene 1 visible 0`。三角形仍在快照中，已经落到相机后方。

恢复相机位置，移除两行临时代码。继续[渲染并读回图像](forward.md)。
更多边界见[场景与视图参考](../reference/rendering.md)。
