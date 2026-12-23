<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 发布与验收

当前源码的交付条件见[实施计划](../plans/implementation.md)。对外发布前要固定候选提交，
核对平台、链接方式、消费测试、运行库部署、许可证和实际制品。按[验收模板](../templates/version-acceptance.md)
记录结果和未验证项。发布操作需要单独授权。

## 版本门禁

1. 在 release 分支按[版本页模板](../templates/version-acceptance.md)准备一份
   `docs/versions/v<版本>.md`，同时更新[版本索引](../versions/README.md)和
   [CHANGELOG](../../CHANGELOG.md)。普通版本直接在页内维护实施计划。
2. 合入 main 前完成计划和专项验收记录，说明限制与发布门槛。发布状态链接本版
   GitHub Release，冻结前不预填候选结果。核对 README 中的版本和下载地址。
3. 使用 `cmake "-DGRANIT_VERSION=<版本>" -P scripts/check_release_docs.cmake` 检查。
   门禁核对模板六节、计划完成标记、发布链接与变更说明。不得绕过检查创建标签或发布制品。

旧版 SDK 停止常规发布，旧脚本和工作流仅在归档中保留。

## 冻结提交与验收 SDK

快进路径要求获准的更新身份、保护规则和有效审批均能保留候选提交。
未确认时采用合并后路径。两条路径只选一条，在相应提交运行一次
[SDK Candidate](../../.github/workflows/candidate.yml)。该工作流需要先进入默认分支。

- 快进路径在 `release/X.Y.Z` 上冻结完整提交，同时记录远端 main 的完整 SHA。
- 合并后路径按普通 PR 完成集成，冻结实际 main 提交。若候选发生变更、无法快进或
  合并产生新 SHA，须在最终提交重新完成全部适用验收。不得复用临时合并提交的结果。

手动选择对应分支，输入完整 `commit` 与 `version`（不带 v）。工作流先核对版本、
检出和文档，随后通过 `git archive` 从冻结提交生成一份[精简源码包](build.md#使用发布源码包)。
七组作业分别下载并核对它的 SHA-256，从解包目录运行父工程消费。Linux 四组、
Windows 两组和 Emscripten 仍执行平台编译、安装、迁移、独立消费和部署检查。
Linux Clang 共享另跑桌面。普通平台工作流与 PR 不生成候选归档。

从 0.77.1 起，宿主作业在无仓库检出的工作目录验证同一源码包的摘要，解包后独立
构建 `granit_shader_compiler`。宿主和七组 SDK 均成功才允许汇总。保留 0.77.0
的历史清单规则。0.77.1 至 0.85.0 使用单文件编译器，后续版本还须包含命令实现、
私有头及标准程序清单。精简包按[源码文件清单](../../scripts/release_assets.py)逐项核对。

汇总作业核对同一次运行尝试的源码包和七个内部 SDK，包括构建身份、源码摘要、
依赖、许可文件及包内文件集。部分重跑不能混用旧制品。
汇总后，独立的 Linux 作业只检出验证脚本与消费夹具，用汇总作业输出的摘要复核清单，
在 Lavapipe 上[隔离复验](ci.md#独立复核候选-sdk)四个已生成的 Linux SDK。
该作业不参与 PR，失败时整个候选不能用于发布。验收运行成功后，只从 `accepted-<SHA>-<尝试>`
取出以下三个发布附件，不重新压缩。

- `granit-X.Y.Z.tar.gz` 是七组父工程实际消费的同一份源码。
- `release-manifest.json` 的 `artifacts` 列出源码包及逐文件大小与摘要，
  `validation` 记录各平台的内部 SDK 摘要、组件、ABI 和[依赖来源](third-party-dependencies.md#sdk-许可文件)。
- `SHA256SUMS` 覆盖源码包和清单。清单自身的可信 SHA-256 单独取自工作流摘要页。

在 GitHub Release 说明中记录运行链接、完整 SHA、运行 ID、尝试编号、制品 ID、
清单摘要与验收结果。草稿和公开下载复核结果随发布证据留存，无需回写冻结版本页。
按[验收模板](../templates/version-acceptance.md)另核实同提交的 Chrome、宿主工具、
故障、许可和适用专项。任一必需项缺失均停止。禁止从不受信任的分支运行带发布凭据的代码。
v0.76.0 的九个历史附件继续使用原有清单整批复核。

## 单个 SDK 离线复核

内部排查时从对应的 `sdk-<preset>-<尝试>` 取出归档，配合同轮外部清单、
可信摘要和[校验脚本](../../scripts/release_assets.py)，用 Python 3.11 以上运行。

```bash
preset=windows-msvc-release
python -I -S release_assets.py verify-sdk "granit-$preset.tar.gz" release-manifest.json "$preset" "$digest"
```

该命令只读检查指定平台包。草稿与公开下载均按下节核对完整发布目录。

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
