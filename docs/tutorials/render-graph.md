<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 用两个通道构建第一张渲染图

打开 [graph_minimal.cpp](../../examples/headless/graph_minimal.cpp)，按
[无窗口示例说明](../../examples/headless/README.md)构建并运行 `granit_graph_minimal`。
沿用[上一课](buffer.md)的回读方式，这次用清零通道产生输入。

## 1. 找到写入产生的新版本

`create_buffer` 声明名为 `tmp` 的 4 字节临时资源。
`graph.clear_buffer("clear", tmp, {0, 4})` 从偏移 0 开始清零 4 字节，
返回写入后的版本 `data`。只有这个范围可供后续读取。

## 2. 留住回读结果

`graph.read_buffer("download", data, {0, 4})` 读取新版本，自动登记副作用。
即使没有后续通道消费下载结果，图也会保留回读及其依赖的清零通道。
若误传初始版本 `tmp`，图会拒绝读取未初始化的字节。

`std::move(graph).compile()` 冻结定义并生成计划。`execution.begin` 启动准备。
`execution.poll(d)` 返回未就绪时，`co_await next_tick()` 让出执行器，
等[宿主](../../examples/common/application.h)再次推进实例后重试。
就绪后提交，由 `print_readback` 检查回执并取得下载结果。

## 3. 把传输范围改成 16 字节

先确认输出为 `read 4 bytes, first byte 0`。再一起修改三个位置。

1. 把 `create_buffer` 的容量从 4 改为 16。
2. 把 `clear_buffer` 的范围改为 `{0, 16}`，写满新容量。
3. 把 `read_buffer` 的范围也改为 `{0, 16}`。

重新构建后应看到 `read 16 bytes, first byte 0`。如果仍为 4，先核对回读范围和实际运行的程序。
更多排查方法见[渲染图参考](../reference/render-graph.md)。

还原改动。下一步[构建三角形场景](scene.md)，随后把下载通道接到前向渲染的颜色输出。
