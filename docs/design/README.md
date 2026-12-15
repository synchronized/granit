<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 目标设计

本页保留尚待验证的设计条件。已接受的架构取舍见[决策索引](../decisions/README.md)，
各方向的优先级见[路线图](../roadmap.md)。

## Resource Table 何时适合扩大使用范围

[现有实验性接口](../reference/resource-table.md)已经提供资源索引能力。
将它推广为更多材质的默认路径前，应以相同的场景、设备和画面结果比较两种绑定方式。
[首轮压力对照](../versions/v0.61.0-acceptance.md)提供了测量起点。

- 固定材质数量、纹理分布与更新频率，分别记录绑定创建、更新、切换的 CPU 成本和 GPU 帧耗时。
- 在资源仍被 GPU 使用时销毁并重建资源，验证旧索引不会访问复用后的槽位。
- 在不支持原生资源表的设备上验证传统 Bind Group 回退，记录缺少回退变体时的失败行为。

只有真实负载的收益可重复、生命周期安全且目标设备覆盖明确后，才重新评估默认路径。
