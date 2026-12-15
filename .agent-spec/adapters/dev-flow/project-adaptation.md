<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

## Granit 开发与交付

路径相对于仓库根目录，授权与提交要求见根 `AGENTS.md` 的推荐工作流。

- 从 `docs/roadmap.md` 定位任务，核对 `docs/versions/`、`docs/plans/` 和 `docs/records/`
  中对应版本的交付范围、计划与验收记录。
- 按 `docs/guides/ci.md` 选择验证范围，核对 `.github/workflows/` 中的触发条件。
  仅修改文档时可在仓库根目录运行
  `cmake -DGRANIT_SOURCE_DIR=. -P tests/cmake/check_documentation.cmake`。
- 发布前按 `docs/guides/release.md` 核对组件与制品。用 `scripts/release.ps1` 或
  `scripts/release.sh` 准备版本，按根规范完成版本发布收口后才可按授权执行发布脚本。
