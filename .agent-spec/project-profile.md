<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

## 适用范围

本文件适用于仓库根目录及其所有子目录。所有自动化代理、协作者和代码生成工具在修改本项目时
都应遵守这些约定。子目录如有更具体的 `AGENTS.md`，其规则仅覆盖对应目录，并与本文件共同生效。

## 项目概览

Granit 是面向桌面 Vulkan 和浏览器 WebGPU 的 C++20 渲染库，服务游戏引擎、实时应用和图形工具。
公共入口位于 `include/granit/`。使用原生 C++20 和 Caors 类型，保持后端原生对象私有。
0.x 不承诺 API 或 ABI 稳定。架构和组件分别见 `docs/concepts/architecture.md` 与
`docs/reference/modules.md`。

## 通用沟通要求

- 对外说明、进度更新和总结使用中文。
- 代码注释和文档使用中文。
- 回答保持简洁、直接、可执行。
- 不展示内部思考过程；需要解释时提供简要判断依据或排查摘要。
- 不确定的设计问题应先说明假设和影响，不要将猜测写成已经确定的项目事实。

## 开发范围与架构约束

- 根目录和根预设构建当前源码。先查 `docs/README.md` 和调用方，按 `docs/design/README.md`
  核对已接受的目标契约。任务与前置见 `docs/plans/implementation.md`，证据见
  `docs/records/acceptance.md`。尚未验证的设计不得作为已交付能力。
- 设备域管理资源身份与寿命。所有者、借用、命令保活、提交完成及安全退休分别建模。
  拒绝跨设备和失效身份。宿主负责推进、窗口和事件循环，关闭时必须继续推进至排空。
- GPU、渲染图、通用渲染和标准效果各自维护边界。后端实现集中在 `src/gpu/backends/`，
  公共头和链接接口不得泄漏 Vulkan 或 WebGPU 原生类型、头文件、宏和依赖。
  HLSL 是着色器源码入口。宿主工具和目标运行库分离。
- 旧版 SDK 集中在 `legacy/`。维护该目录时另遵守 `legacy/docs/engineering.md`
  与对应版本契约。不得沿用旧模块状态、所有权或公共调用模型来实现当前工程。
  复用与数据保护范围见 `docs/design/reconstruction.md`。本次文档归档不授权删除源码、
  撤销发行承诺、跨仓修改或发布。
