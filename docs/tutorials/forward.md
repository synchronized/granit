<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 渲染并读回第一张离屏图像

继续使用[上一课](scene.md)的 [forward_rendering.cpp](../../examples/headless/forward_rendering.cpp)。
确认相机已复位且 `render` 会执行到结束。目标是让 `granit_forward_rendering`
把标准前向渲染的颜色输出交给 CPU。

## 1. 取得这一帧的渲染配方

在 `render` 中找出 `tone`、`light` 和 `renderer`。示例用标准着色器库准备色调映射
和环境光，再创建可共享的 `forward_renderer`。`forward_view_state` 只服务当前视图。

`renderer.begin` 接收上一课得到的 `view`。用 `co_await state.wait()` 等待场景准备完成，再用 `completed`
取出 `recipe`。此时拿到的是构建图所需的配置，像素还没有交给 CPU。

## 2. 找到最终颜色的去向

找到 `recipe.definition.add_texture_readback("readback", recipe.color)`。
这里用 `recipe.color` 选择色调映射后的颜色。管线构建时根据这个键取得本帧的纹理版本，
再用[渲染图](render-graph.md)登记回读。若删除这行，宿主将拿不到下载结果。

`instantiate` 创建管线实例，`runtime.build` 生成本帧计划。
`execution.poll` 就绪后才提交。最后由 [host.h](../../examples/headless/host.h)
分别等待提交与回读，并打印字节数和首字节。

## 3. 用输出尺寸核对读回结果

按[无窗口示例说明](../../examples/headless/README.md)构建并运行。先预测字节数，
再对照终端输出。构建帧时使用 `rgba16_float`，回读的是经过色调映射的 `rgba8_unorm`，
每个像素占 4 字节。

| 练习 | `view.consume` 输出尺寸 | `runtime.build` 帧宽高 | 预期回读 |
|---|---|---|---|
| 原程序 | 128 × 128 | 128 × 128 | 65,536 字节 |
| 缩小输出 | 64 × 64 | 64 × 64 | 16,384 字节 |

将两处 `128, 128` 同时改成 `64, 64`，重新构建并运行。保持阴影分辨率 256 不变。
宽高都减半，读回长度应变为四分之一。首字节只代表首像素的一个通道，
不能据此判断三角形、照明或阴影是否正确。

恢复原尺寸。接下来在[宿主编译 Slang](slang.md)，了解着色器代码如何变成阶段制品。
多视图处理见[标准效果参考](../reference/standard.md)。
