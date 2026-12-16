<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 版本验收模板

按[发布流程](../guides/release.md)创建 `docs/versions/vX.Y.Z-acceptance.md`。
关联同目录的版本页，记录验收提交、日期、工具链、环境、命令、结果和可复核的证据。
按实际范围填写各项，不适用项说明原因。

## 功能完成条件

- [ ] 公共 C API、C++ 包装和所有权语义已同步。
- [ ] Vulkan 与 WebGPU 实现或明确的能力降级已经完成。
- [ ] 错误、取消、生命周期和诊断路径已经覆盖。
- [ ] Reference、Guide、迁移说明和 Changelog 已更新。

## 验证矩阵

- [ ] Windows shared/static。
- [ ] Linux shared/static。
- [ ] C11/C++20 公共头、ABI 快照和安装 Consumer。
- [ ] Emscripten 构建与 Chrome WebGPU 验收。
- [ ] Documentation 与 `git diff --check`。
- [ ] Release Candidate 两套共享库 SDK、安装审计、manifest 和 SHA-256 校验。

## 发布条件

- [ ] 根项目版本、生成版本与候选标签一致。
- [ ] 计划状态、路线图摘要和发布验收记录一致。
- [ ] Candidate 基于 `main` 的目标提交，且工作区干净。
- [ ] 标签指向 manifest 记录的同一提交。
- [ ] 正式 Release 直接晋级已验证候选，不重新构建。
- [ ] Release 非草稿，两套共享库 SDK 与 `SHA256SUMS` 均可公开下载并通过复验。

## 未验证项与风险

- [ ] 所有未验证平台、硬件路径和已知限制均已明确记录。

## 发布状态

填写实际完成的阶段、对应提交、标签、Release 和公开制品校验结果。未执行的检查明确标注。
