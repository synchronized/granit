<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 发布与验收

当前源码的交付条件见[实施计划](../plans/implementation.md)。对外发布前要固定候选提交，
核对平台、链接方式、消费测试、运行库部署、许可证和实际制品。按[验收模板](../templates/version-acceptance.md)
记录结果和未验证项。发布操作需要单独授权。

## 版本门禁

1. 在 release 分支准备 `docs/versions/v<版本>.md` 和 `docs/versions/v<版本>-acceptance.md`。
   版本页保留状态、实施计划和发布门槛。同步更新 [CHANGELOG](../../CHANGELOG.md)。
2. 合入 main 前，完成实施计划和验收记录的发布状态。核对 README 中版本和下载地址。
3. 使用 `cmake "-DGRANIT_VERSION=<版本>" -P scripts/check_release_docs.cmake` 检查。
   版本页、验收记录和变更说明均须完整。不得绕过检查创建标签或发布制品。

现有发行脚本服务于已发布的 SDK，具体命令见[发行维护流程](../../legacy/docs/guides/release.md)。
新 SDK 发布前须先完成打包与独立部署验收，不能直接套用历史制品说明。
