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

旧版 SDK 停止常规发布，旧脚本和工作流仅在归档中保留。

## 冻结提交与验收 SDK

快进路径要求获准的更新身份、保护规则和有效审批均能保留候选提交。
未确认时采用合并后路径。两条路径只选一条，在相应提交运行一次
[SDK Candidate](../../.github/workflows/candidate.yml)。该工作流需要先进入默认分支。

- 快进路径在 `release/X.Y.Z` 上冻结完整提交，同时记录远端 main 的完整 SHA。
- 合并后路径按普通 PR 完成集成，冻结实际 main 提交。若候选发生变更、无法快进或
  合并产生新 SHA，须在最终提交重新完成全部适用验收。不得复用临时合并提交的结果。

手动选择对应分支，输入完整 `commit` 与 `version`（不带 v）。工作流核对版本与检出，
执行文档门禁、Linux 四种配置、Windows 两种配置和 Emscripten。各作业在安装后生成
含 `granit/` 与 `caors/` 的归档，解包后运行独立消费与部署检查。Linux Clang 共享另跑桌面。
普通平台工作流与 PR 不生成候选归档。不要为同一轮候选重复派发相同平台。

七个 SDK 同属一次运行尝试，重跑部分失败作业不能混入上次制品。汇总前校验各归档
与解包时的摘要。保存工作流链接、完整 SHA、运行 ID、尝试编号、制品 ID 和
**工作流摘要页中的清单 SHA-256**，在制品过期前独立保存这一批文件与验收记录。
准备发布的目录只包含七个归档、`release-manifest.json` 和 `SHA256SUMS`。
此清单仅覆盖运行库 SDK。若交付范围不同，先调整清单并验收最终字节。

候选工作流仅覆盖上述平台构建和消费。按[验收模板](../templates/version-acceptance.md)
另核实同提交的 Chrome、宿主工具、故障、许可和适用专项，记录审批和运行链接。
任一必需项缺失均停止。禁止从不受信任的分支运行带发布凭据的代码。

## 单个 SDK 离线复核

含 `sdk.json` 的候选包支持单包校验。准备受信任的同版本
[release_assets.py](../../scripts/release_assets.py)、Python 3.11 以上、选定的归档和
`release-manifest.json`。从验收记录单独取清单摘要，先核实记录中的提交和运行。
在没有源码、CMake 和网络的目录中执行以下命令，替换版本与摘要变量。

```bash
preset=windows-msvc-release
python -I -S release_assets.py verify-sdk "granit-$version-$preset.tar.gz" \
  release-manifest.json "$preset" "$digest"
```

成功只说明这一包通过复核。发布仍需 `verify` 对照同轮七包、完整附件集合和
`SHA256SUMS`。v0.76.0 公开附件沿用原有整批验证，不能用单包命令补造构建记录。

- 包根的 `sdk.json` 记录提交、运行尝试、配置、工具链、ABI 和依赖来源。
  `files` 覆盖两个前缀内普通文件的相对路径、字节数和 SHA-256，符号链接记录相对目标。
  打包前和迁移解包后对照，再以解包结果运行消费者。清单自身由归档摘要覆盖。
- 外部清单各归档条目的 `sdk` 列出组件、构建记录和[依赖分发方式](third-party-dependencies.md#sdk-许可文件)。
  汇总、草稿和公开下载复核均从归档重新计算。单包复核不解包或执行包内代码。
- 候选使用锁定源码与自举的 CaorsBuild，关闭 Tracy。没有可追溯来源的本地覆盖和
  额外运行库不进入该发布矩阵。非 Actions 试包使用 `local` 和编号 0，无法作为发布输入。

## 只读核对与发布

在已审查且干净的验收提交根目录使用 Python 3.11 以上和已登录的 GitHub CLI。
先刷新远端引用。以下 Bash 示例中的 `directory` 位于工作树外或忽略目录。
`digest` 必须取自独立留存的验收记录，不能从待检文件反推。

```bash
git fetch origin main
args=("$version" "$commit" "$run" "$attempt" "$digest")
python -B scripts/release_gate.py ff "$directory" "${args[@]}" --base "$base"
python -B scripts/release_gate.py tag "$directory" "${args[@]}"
python -B scripts/release_gate.py publish "$directory" "${args[@]}"
python -B scripts/release_gate.py draft "$draft_directory" "${args[@]}"
python -B scripts/release_gate.py download "$new_directory" "${args[@]}"
```

以上为分阶段命令，不能连续执行。[只读脚本](../../scripts/release_gate.py)核对工作流身份、
成功状态、分支、SHA、文件集和摘要。脚本不批准或执行远端写入。

1. 仅快进路径执行 `ff`。重新检查审批、规则和引用，经授权用普通非强制推送将
   `$commit:refs/heads/main` 快进到候选提交。核实本次更新的远端记录。拒绝或漂移时停止。
2. 两条路径都执行 `tag`。确认 main 等于验收 SHA 且标签未占用。取得发布授权后显式在
   该提交创建 `vX.Y.Z`，仅推送该标签。已有标签或网络失败时先查询远端，禁止强推。
3. `publish` 复核远端标签解析结果与主线祖先关系。经授权使用
   `gh release create "v$version" "$directory"/* --verify-tag --draft --generate-notes`
   创建草稿。执行 `draft` 下载草稿至新目录，核实后再按授权公开。
   不重建、不使用覆盖选项。替换、签名或重打包后必须重新验收受影响的字节。
4. 公开后执行 `download`，传入不存在的新目录。脚本下载全部附件，拒绝多余、缺失或
   摘要不符的文件。单列公开结果和复核记录，异常时停止交接。Tag 和 Release 不触发构建。

单独复核已下载的副本时可离线执行以下命令。

```bash
python -B scripts/release_assets.py verify "$draft_directory" "${args[@]}"
```
