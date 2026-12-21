<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 版本页模板与验收清单

按[发布流程](../guides/release.md)创建 `docs/versions/vX.Y.Z.md`。复制下列结构并替换版本号与说明。
实施期间如实记录进度，完成后才将实施计划首句改为 `**已完成。**`。

```markdown
# Granit X.Y.Z

## 交付范围

说明本版交付对象和边界。

## 实施计划

实施中。列出关键工作和依赖，复杂专题链接独立计划。

## 接入与升级

说明兼容性和升级动作，无需迁移也要说明。

## 专项验收与限制

列出已验证的提交、日期、环境、方法、结果和未验证项，区分开发验证与候选验收。

## 发布门槛

说明通用清单之外的专项要求，无额外要求时引用发布流程。

## 发布状态

公开状态与附件见 [GitHub Release](https://github.com/synchronized/granit/releases/tag/vX.Y.Z)。
```

以下清单用于逐项核对，无需复制到版本页。不适用项记录原因。
冻结提交后生成的验收身份、结果和下载证据按发布流程留存。

## 功能完成条件

- [ ] C++20 公共接口、所有权和关闭语义已同步。
- [ ] Vulkan 与 WebGPU 实现或明确的能力降级已经完成。
- [ ] 错误、取消、生命周期和诊断路径已经覆盖。
- [ ] Reference、Guide、迁移说明和 Changelog 已更新。

## 验证矩阵

- [ ] Windows shared/static。
- [ ] Linux shared/static。
- [ ] 公共头、导出目标、Caors 运行库和独立安装消费者。提供 C 绑定时补验 C11 与 ABI。
- [ ] Emscripten 构建与 Chrome WebGPU 验收。
- [ ] Documentation 与 `git diff --check`。
- [ ] 七组父工程使用同一源码摘要，内部 SDK 安装与依赖审计通过，发布目录仅含源码包、清单及校验文件。

## 发布条件

- [ ] 根项目版本、生成版本与候选标签一致。
- [ ] 计划状态、路线图摘要和发布验收记录一致。
- [ ] 记录验收路径、实际检出 SHA、运行 ID、尝试编号、制品 ID 和独立留存的清单摘要。
- [ ] 快进路径核实主线更新到候选 SHA，合并后路径核实最终提交。工作区干净。
- [ ] 标签指向 manifest 记录的同一提交。
- [ ] 正式 Release 直接晋级已验证候选，不重新构建。
- [ ] Release 非草稿，已批准的制品与 `SHA256SUMS` 均可公开下载并通过复验。

## 未验证项与风险

- [ ] 所有未验证平台、硬件路径和已知限制均已明确记录。
