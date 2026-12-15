<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 路线图

## 当前阶段

Granit 处于 0.x。最近发布的 [v0.74.1](versions/v0.74.1.md) 修复了对象拾取相关的资源释放问题。
版本范围和实际验证结果见[版本与验收](versions/README.md)。当前接口以[文档中心](README.md)
的参考资料和公共头文件为准。

## 暂缓与重新评估条件

| 方向 | 当前决定 | 恢复条件 |
|---|---|---|
| [Resource Table 推广](design/README.md) | 保持实验性 | 真实材质负载证明收益且回退路径通过验证 |
| Clustered Forward | 暂缓 | 多光源负载稳定超过当前 Forward 路径预算 |
| Cascaded Shadow Maps | 暂缓 | 大尺度室外场景证明单方向光 Shadow Map 不足 |
| 公共 glTF/Scene SDK | 暂缓 | 至少第二个独立 Consumer 需要复用示例私有加载器 |
| 公共执行器或线程池 | 暂缓 | 至少第二个模块需要相同调度与取消契约 |
| Android | 待规划 | 明确 NDK、Surface、生命周期、输入和 CI 设备矩阵 |
| 稳定 ABI | 待决策 | 稳定 component 范围和兼容门槛全部满足 |

这些方向互不构成前置依赖。测量或 Consumer 证据不足时继续使用当前实现，不提前扩展公共 ABI。

## 长期方向

- 保持 Renderer、RenderPipeline、Window、AssetTools 与第三方 Integration 的单向依赖。
- 继续以 Vulkan 和浏览器 WebGPU 的共同语义为公共契约，不为表面对称模拟不安全能力。
- 用格式版本管理持久化资产兼容，用 component 分别声明 API/ABI 稳定等级。
- 优先改进真实上游接入、诊断、性能测量和发布复现，再增加渲染特性。
- 原生后端互操作若出现明确需求，作为显式不稳定高级接口设计，不污染基础 API。
