<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 版本迁移指南

每个发布版本的完整变化以 [Changelog](../../../CHANGELOG.md) 为准。只有升级需要修改调用代码、构建
配置、生命周期管理或已有资产时，项目才提供独立迁移指南；没有列出的版本跨度不需要额外的手工
迁移步骤。

当前升级路径：

> 本页及下方迁移文档描述对应历史版本的升级方式，不定义当前 API。当前接口和兼容承诺以
> [版本与兼容策略](../reference/compatibility.md)及对应 Reference 为准。

- [Window API 迁移](migrate-window-api.md)：更新窗口标志宏，并可选用统一原生窗口快照接口。

- [从 0.40 迁移到 0.41](migrate-0.40-to-0.41.md)：更新标准 PBR Material 与 Shader Library，
  并按真实材质语义选择新版 Variant。
- [从 0.33 迁移到 0.34](migrate-0.33-to-0.34.md)：AssetTools Builder 结果统一改为单次
  `result_get_info` 查询。
- [从 0.28 迁移到 0.29](migrate-0.28-to-0.29.md)
- [从 0.24 迁移到 0.25](migrate-0.24-to-0.25.md)
- [从 0.23 迁移到 0.24](migrate-0.23-to-0.24.md)

历史迁移指南：

- [从 0.21 迁移到 0.22](migrate-0.21-to-0.22.md)
- [从 0.20 迁移到 0.21](migrate-0.20-to-0.21.md)
- [从 0.19 迁移到 0.20](migrate-0.19-to-0.20.md)
- [从 0.18 迁移到 0.19](migrate-0.18-to-0.19.md)
- [从 0.17 迁移到 0.18](migrate-0.17-to-0.18.md)
- [从 0.16 迁移到 0.17](migrate-0.16-to-0.17.md)
- [从 0.15 迁移到 0.16](migrate-0.15-to-0.16.md)
- [从 0.14 迁移到 0.15](migrate-0.14-to-0.15.md)
- [从 0.13 迁移到 0.14](migrate-0.13-to-0.14.md)
- [从 0.12 迁移到 0.13](migrate-0.12-to-0.13.md)
- [从 0.11 迁移到 0.12](migrate-0.11-to-0.12.md)
- [从 0.10 迁移到 0.11](migrate-0.10-to-0.11.md)
- [从 0.9 迁移到 0.10](migrate-0.9-to-0.10.md)
- [从 0.8 迁移到 0.9](migrate-0.8-to-0.9.md)
- [从 0.7 迁移到 0.8](migrate-0.7-to-0.8.md)
- [从 0.6 迁移到 0.7](migrate-0.6-to-0.7.md)
- [从 0.5 迁移到 0.6](migrate-0.5-to-0.6.md)
- [从 0.4 迁移到 0.5](migrate-0.4-to-0.5.md)
- [从 0.3 迁移到 0.4](migrate-0.3-to-0.4.md)
- [从 0.2 迁移到 0.3](migrate-0.2-to-0.3.md)

历史指南描述对应版本当时的接口，不作为当前 API 参考。当前接口与兼容承诺见
[版本与兼容策略](../reference/compatibility.md)。
