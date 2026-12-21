<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# CI 与发布优化提案

> 历史方案。以下内容保留当时的讨论和约束，当前工作见[活动清单](../implementation.md)。

已采用候选快进优先、合并后验收回退的方案。当前操作见[验证指南](../../guides/ci.md)
和[发布门禁](../../guides/release.md)。远端保护与真实发布仍需单独授权和验证。
本方案面向新版 SDK，旧版保持归档。仅调整验收时机和证据复用，保留发布前的完整检查。

## 触发与重复验证审计

调查基线为 2026-12-17 的工作分支 `afea0c3c`、远端 main `48ad200a` 和归档 `5416b6d2`。

| 阶段 | 已核实的触发方式 | 重叠或缺口 |
|---|---|---|
| PR | [Quick Check](../../../.github/workflows/quick-check.yml) 响应 PR 和手动运行，始终检查文档，代码走 Linux Clang 共享或 Web 之一 | headers 与 core 执行相同的完整单配置测试，含安装和父工程消费。混合改动遇到 Web 路径会漏掉原生验证 |
| 版本准备 | 旧版脚本本地更新文件，可选提交。准备 PR 走普通 Quick Check。新版保留[文档门禁](../../../scripts/check_release_docs.cmake) | 版本文件可能触发原生构建。手动 Documentation、单配置和后续完整矩阵可能重复同一检查 |
| 平台验证 | 当前 Linux、Windows、Emscripten 和 Documentation 手动触发，前三者复用 [Core](../../../.github/workflows/core.yml) | Linux native 已覆盖 desktop。额外派发 desktop 会重复 Clang 共享和桌面测试。main 的镜像工作流只响应指定镜像文件的推送或手动请求 |
| Tag 与 Release | [旧版 Release](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/.github/workflows/release.yml) 从 main 手动运行，构建、测试、打包、发布并下载。新版无对应入口 | 未发现 Tag 或 Release 事件自动重跑矩阵。旧发布任务会再做部分平台构建和测试，也有独立的包装与部署检查。旧入口允许覆盖同名附件，不能沿用 |

抽查 [Linux](https://github.com/synchronized/granit/actions/runs/44906400979)、
[Windows](https://github.com/synchronized/granit/actions/runs/44906401115) 和文档运行在
`26689b24`。随后[发布](https://github.com/synchronized/granit/actions/runs/44907214002)
对应 `ae4d499c`，[下一次发布](https://github.com/synchronized/granit/actions/runs/44913651896)
对应 `c0bf848b`。三次提交不同，不能据此计算同提交重复率。

[Caors 发布指南](https://github.com/synchronized/caors-core/blob/a52c46849cb59ae4e784d1ff4089bd60cd566fde/docs/engineering/release.md)
采用合并后验收。v0.17.0 标签和合并提交均为 `a52c4684`，四个手动工作流通过。
借鉴其[下载复核](https://github.com/synchronized/caors-core/blob/a52c46849cb59ae4e784d1ff4089bd60cd566fde/scripts/verify_release_download.py)
对独立清单的核对方式。Granit 另需覆盖 GPU 后端、宿主工具和实际 SDK 消费。

## 按风险安排 PR 检查

保留现有手动入口和预设。自动分类读取事件中的实际目标与来源提交，
用共同祖先计算变更，包含删除和改名前后的路径。多类别取并集，分类失败禁止按低风险通过。
PR 默认验证[临时合并结果](https://docs.github.com/en/actions/reference/workflows-and-actions/events-that-trigger-workflows#pull_request)，
记录实际检出 SHA。设置固定名称的汇总检查，必需作业缺失、失败、意外跳过或取消均不通过。

| 变更 | 在差异和文档检查之外执行 |
|---|---|
| 仅文档、规范、版本描述 | 适用的索引、规范校验和版本门禁。可执行脚本、参与编译的版本源和测试数据另分类 |
| 普通实现与测试 | Linux Clang 共享构建及单元测试，按组件补受影响用例。纯 Web 后端执行 Emscripten，混合改动加原生 |
| 公共头、链接、安装、依赖锁 | 原生共享和静态安装、独立消费者、父工程及宿主插件检查。涉及 DLL 加 Windows，跨后端接口加 Web |
| CI、发布与未知路径 | 校验工作流和脚本，按影响补平台与无发布权限的演练。未知改动至少原生与 Web，人工核对遗漏 |

同一 PR 新提交可取消过时的快速检查。保留正在进行的候选和发布作业。
发布前仍须完整验收。普通 PR 结果只在可信来源、实际提交、输入与检查范围均匹配时复用。

## 发布路径与分支保护

GitHub API 返回 main 未受保护，分支保护接口报告 Branch not protected，有效规则及
含继承的规则集均为空。调查时 main 为工作分支祖先，领先 0、落后 133 个提交。
这只能证明当时 Git 历史可快进。仓库启用了 merge、squash、rebase，
[常规合并方式](https://docs.github.com/en/pull-requests/reference/pull-request-merges)
均不能保证候选提交身份不变。

优先评估下列快进路径。启用前须明确谁可以更新 main 和版本标签，限制强推、删除和
未经审核的写入，验证审查和必需检查对实际更新身份有效。若规则要求平台合并，或无法
保证受控写入，则采用合并后验收。不得用管理员权限绕过保护。规则变更须另行授权。

1. 在 release 分支完成版本页、实施计划、验收记录发布状态、CHANGELOG 和版本一致性检查。
   冻结完整候选 SHA 与目标 main SHA。实际运行记录放在独立证据中，避免写回自身 SHA。
2. 从可信工作流对候选提交执行一次完整验收并生成最终制品。逐作业核实实际检出 SHA，
   检查平台、配置与结果。未经信任的 PR 代码不接触发布凭据。
3. 经授权后刷新引用并复查规则、审查、检查、候选未变及 main 祖先关系。目标移动时停下复核。
   仅允许[非强制快进](https://docs.github.com/en/rest/git/refs#update-a-reference)到该完整 SHA。
   核对远端更新结果和更新记录，确认 main 落在候选提交。拒绝或结果不明时禁止打标签。
4. 若不能保证快进，优先在运行矩阵前选择常规 PR 合并。固定实际合入 main 的完整 SHA，
   对该提交执行一次完整验收和制品生成。若候选已验收但最终 SHA 改变，必须重验，
   即使文件树相同。检查失败则修复后重新冻结。
5. 两条路径共用发布门禁。经独立授权后，核实版本和标签可用，显式在验收 SHA 建 Tag，
   核对远端标签解引用结果，再从已验收文件创建 Release。Tag 与公开事件不派发完整矩阵。

## 制品与验收门禁

- 完整矩阵以[交接条件](../implementation.md)及实际分发清单为准。保留 Linux 双编译器、
  Windows 共享与静态、Web、浏览器、桌面、宿主工具、故障与专项验收。缺少平台证据时阻止发布。
- 从最终归档解包，核对版本、依赖、许可、运行库、安装重定位和独立消费。记录完整提交、
  工作流与运行 ID、尝试次数、工具链、锁文件、制品 ID、文件名、大小和 SHA-256。
  由可信作业独立保留原始清单及其摘要，留存期须覆盖审批和下载复核。
- 发布作业仅取指定运行的已验收字节，逐项比对清单。过期、缺失、来源不明或不匹配即停止。
  签名、重打包或重建改变字节后重新验收受影响制品。公开前核对草稿附件，禁止覆盖。
  网络失败先查询标签和附件状态。冲突停止，不移动已有标签。
- 公开后从空目录重新下载全部约定附件，用发布前留存的清单核对完整文件集合及摘要，
  检测缺失、多余、重名和篡改。单列候选验收、公开发布和下载复核结果。失败时报告差异并停止交接。

## 实施顺序与预期收益

1. 先补分类测试，覆盖纯文档、版本源、混合后端、重命名、未知路径和失败汇总。
   以影子检查比对新旧选择，确认现有必需检查名称兼容后切换。
2. 先在无写权限下演练合并后路径与清单校验，再验证快进条件。演练 main 漂移、
   SHA 不同、作业取消、制品过期、附件缺失或额外、摘要不符及重试。禁止真实打标或上传。
3. 经独立授权后启用发布入口和适用保护。目标为每个未改变的发布提交只做一轮完整验收，
   打标与发布阶段零重建。以各类 PR 的作业数、运行分钟、重复检查和漏测数对比，
   暂无可靠节省百分比。快进减少验收后变更的风险，代价是写入治理和竞态处理；
   合并后路径更兼容现行 PR 审查，但失败时 main 已包含待修复提交。
