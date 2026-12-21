<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 用两个通道构建第一张渲染图

打开 [graph_minimal.cpp](../../examples/headless/graph_minimal.cpp)，按
[无窗口示例说明](../../examples/headless/README.md)构建并运行 `granit_graph_minimal`。
沿用[上一课](buffer.md)的回读方式，这次用清零通道产生输入。

## 1. 找到写入产生的新版本

`create_buffer` 声明一个名为 `tmp` 的 4 字节临时资源。`clear` 通道用
`write_mode::discard` 表示不读取旧内容，`coverage::full` 承诺覆盖全部字节。
检查 `record` 回调中的 `clear_buffer`，确认实际清零区间也覆盖 4 字节。

`graph.write` 返回的 `data` 代表写完后的版本。`download` 通过
`graph.read(read, data)` 指定要读的内容，图由此知道清零必须在下载前完成。

## 2. 留住回读结果

回读的结果交给 CPU，没有后续通道再读取它。找到 `graph.side_effect(read)`，
它把下载标记为必须保留的操作，同时保留下载依赖的清零通道。
单独声明先后顺序无法保证通道保留。

`finish` 冻结定义，`compile` 生成计划。`execution.begin` 启动准备。
[宿主](../../examples/headless/host.h)的 `finish` 在 `poll` 成功值为 `false` 时继续推进实例。
就绪后才调用 `submit`。外层成功时还要检查队列回执，这一步由 `h.submit` 完成。

## 3. 把传输范围改成 16 字节

先确认输出为 `read 4 bytes, first byte 0`。再一起修改三个位置。

1. 把 `create_buffer` 的容量从 4 改为 16。
2. 把 `clear_buffer` 的范围改为 `{0, 16}`，兑现全量覆盖的声明。
3. 把 `read_buffer` 的范围也改为 `{0, 16}`。

重新构建后应看到 `read 16 bytes, first byte 0`。如果仍为 4，先核对回读范围和实际运行的程序。
更多排查方法见[渲染图参考](../reference/render-graph.md)。

还原改动。下一步[构建三角形场景](scene.md)，随后把下载通道接到前向渲染的颜色输出。
