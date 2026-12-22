<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 设备初始化与关闭的公共 API

[使用侧评审](../public-api.md) · [架构](../architecture.md) · [宿主责任](../integration/window-platform.md) · [安全回收](submission-retirement.md)

## 设备创建与关闭入口

v0.269 的 GAF15–23 已约定简单和高级两条路径、非阻塞初始化、初始化操作与可用
Device 分离、稳定状态及显式排空。GWP 规定停帧后宿主仍推进，GSR 规定外部回调静默前
保留上下文。[设备头文件](../../../include/granit/gpu/device.h)定义请求和关闭快照，
[资源所有权](resource-ownership.md)说明关闭后残留身份的限制。
[公共 C++ 接口使用 Caors 类型](../caors-integration.md)已经确认。

**宿主持有 Instance 到最后一轮推进。** 默认路径调用
`instance.request_device()`，无需选择 Adapter。高级路径在同一 Instance 上先选择 Adapter。
每个宿主事件只调用一次 `instance.poll()`。请求可以提前销毁，设备可以单独关闭，
回收工作仍有明确入口。[公开头](../../../include/granit/gpu/device.h)已提供设备初始化、
默认队列检查及关闭。涉及在途提交、映射和呈现时还需等待对应的安全回收条件。

| 调用方案 | 启动成本 | 请求丢弃后由谁推进 |
|---|---|---|
| 未采用的自由函数 `gpu::request_device()` | 少一次显式创建 | 若唯一入口随请求消失，需要证明所有后端都能独立完成清理，或再交给宿主一个对象 |
| 显式 Instance，默认跳过 Adapter | 多保存一个可复用对象 | 宿主继续推进同一 Instance，能在没有 Device 时判断是否可以退出 |

当前使用第二种。首版不引入全局轮询函数、隐式后台线程或强制 Jobs 依赖。

## 默认路径 · 启动、运行和退出

`gpu` 代表 `granit::gpu`。下列片段共用宿主状态。`install`、`report`、`report_once`、
`run_work`、`release_work` 和 `finish_on_return` 由应用提供。只有入口建立成功才注册事件。

```cpp
auto created = gpu::create_instance({});
if (!created.ok()) return report(created.error());
install(std::move(created).value());
```

`create_instance` 返回 `caors::result<gpu::instance>`，同步部分只建立本地入口。
可能等待的探测移入请求。入口创建失败时内部已回滚，不留需要调用方轮询的操作。
`install` 在稳定的宿主存储中构造下列对象。宿主从启动到退出一直能调度它。

```cpp
struct session {
  gpu::instance instance;
  gpu::device_request opening;
  std::optional<gpu::device> device;
  bool stopping = false;

  explicit session(gpu::instance root)
      : instance(std::move(root)), opening(instance.request_device()) {}

  void stop() {
    if (stopping) return;
    stopping = true;
    instance.request_close();
    release_work();  // 即使启动未完成也可调用，释放应用持有的借用和未提交工作
  }

  void tick() {
    instance.poll();
    if (!stopping && !device) {
      auto ready = opening.try_take();
      if (!ready) return;
      if (!ready->ok()) {
        report(ready->error());
        stop();
      } else {
        device.emplace(std::move(*ready).value());
      }
    }
    if (!stopping && device) {
      auto fault = device->error();
      if (fault.failed()) {
        report_once(fault);
        stop();
      } else {
        run_work(*device);  // 完成或用户退出时，宿主安排 stop()
        return;
      }
    }
    auto progress = instance.close_status();
    if (progress.error().failed()) report_once(progress.error());
    if (!progress.drained()) return;
    finish_on_return();  // 本轮返回后注销事件、销毁 session，再释放宿主设施
  }
};
```

示例中 `session` 代表一次启动，应用不会在其存活期间替换 Instance。宿主的
`release_work` 只撤销业务依赖，保留关闭仍需的事件源和资源归还路径。
宿主将退出事件和 `tick` 串行执行，退出优先于下一次普通工作。`stop()` 可发生在首次
`tick` 之前。停止后仍调度 `tick`，不要求再渲染一帧。例中任一启动失败都退出整个会话。
需要重试的工具可在失败后保持 Instance 开放并发起新请求。已关闭的实例不能重开。

## 推进与取值

| 公开操作 | 调用方可以依赖的行为 |
|---|---|
| `instance.poll()` | 在宿主指定线程有界推进本实例的初始化、完成交付和清理，包括关闭中的子设备。无工作也立即返回。不能递归调用。 |
| `request.try_take()` | 只提取结果，不驱动事件。返回 `std::optional<caors::result<T, gpu::request_error>>`。外层空仅表示等待。成功时移交唯一的 Adapter 或 Device。 |
| `request.cancel()` | 撤销尚未移交的结果，重复调用无额外效果。请求仍可提取一次取消或既有失败。不会关闭同一实例的其他请求。 |
| `device.error()` | 返回 `caors::error`，使宿主无需业务帧、提交或日志也能观察设备故障。未报告故障不保证设备仍接纳操作。 |
| `device.request_close()` | 停止该设备的新建和普通提交，保留必要清理。其他设备和实例仍可用。 |
| `instance.request_close()` | 停止新请求，撤销未移交的启动结果，并请求关闭本实例全部已交付设备。无需宿主逐个找回请求。 |
| `device.close_status()`、`instance.close_status()` | 只读快照。`drained()` 只对对应范围成立。`error()` 返回保留的 `caors::error`。`blocked_on()` 给出当前未满足的条件。 |

请求只移动。请求创建即使当场失败也要能通过 `try_take()` 取得原因。`request_error` 持有
`caors::error`、失败阶段和可用的能力差异。后端未提供具体缺项时只报告未匹配。
已取走或已移出的请求再次提取返回对应使用错误，不能重新进入等待，也不重复交付对象。
`report` 在结果离开作用域前保存所需信息。错误分类寿命见[接入边界](../caors-integration.md)。

所有控制操作在同一宿主线程按调用顺序生效。后端可在登记过程中或其他线程回调，
只能写入已准备并独立保活的请求记录，不能重入宿主、直接发布 Device 或借用栈上的描述。
记录按实例代和请求身份隔离。旧代只结算原记录。回调与宿主操作以记录中的同步结算顺序为准，不能用日志时间判定输赢。
每次 `poll` 有限处理并返回，
等待期间由宿主安排下一次事件或响应唤醒，不能自旋或同步等待浏览器 Promise。

## 启动中退出与竞争

**成功移交点是 `try_take()` 把对象交给应用。** 原生创建成功、回调到达或结果已缓存，
都还没有把 Owner 交给应用。取消和成功交付由宿主线程排序。取消后不要求调用方
再接管一个本来不想要的设备。

| 先发生的事件 | 随后的事件 | 可观察结果和清理责任 |
|---|---|---|
| 仍待 Adapter | 取消、关实例或丢弃请求 | 不启动新的设备阶段，迟到的 Adapter 由原实例释放 |
| Device 已创建但结果未取 | 取消或实例关闭 | 禁止移交，实例对已取得的对象执行关闭和清理。观察者可取得取消 |
| 取消已生效 | 成功、失败或重复回调迟到 | 不覆盖取消。结算回调自身的所有权和必要故障，不重复发布或销毁 |
| 已记录初始化失败 | 取消或实例关闭 | 保留首个失败及阶段。只清理已取得的对象，不要求应用伪造 Device |
| 已成功取走 Device | 对原请求取消 | 无效。应用持有 Device，可单独关闭，也可整体关闭实例 |
| 请求被销毁或被移动赋值覆盖 | 后端仍会回调 | 旧请求撤销观察并放弃未取走的对象。实例保留进度和回收责任。移走请求本身不取消操作 |

若已缓存的设备在交付前丢失，取值时交付初始化失败并由实例清理，不能交付已知失效设备。
交付后丢失则由 `device.error()` 和有关操作的结果报告。取消已经生效时保留取消结果，
清理错误仍需通过关闭状态报告。失败后再次启动使用新记录，旧请求的回调不能覆盖新结果。

只想取消本次操作时调用 `opening.cancel()`，可立即丢弃请求并继续推进同一实例。
取消结果只说明不再交付。若调用者还需撤销宿主设施，走实例关闭流程。
任一阶段在允许原生调用前准备回调状态、清理路径和失败交付所需容量。
如果无法保证接手，调用前拒绝，不能把关闭时新分配成功作为安全条件。

## 高级路径 · 先查看能力

仅要求最低限制时使用 `instance.request_device(desc)`。需要先展示能力时按下面三步执行，
复用同一份 `gpu::device_desc desc{}`。宿主持有 `selecting`、`opening` 和 `desc`，
每步在上一步成功后切换阶段。每次事件仍只推进一次 Instance。`report_and_stop`
保存错误并请求整体退出，`show_capabilities` 和 `start_compute` 属于应用。

```cpp
// 首次启动
desc.required_limits.max_buffer_size = bytes_needed;
selecting = instance.request_adapter(desc);
```

```cpp
// 选择阶段的一次事件
auto selected = selecting.try_take();
if (!selected) return;
if (!selected->ok()) return report_and_stop(selected->error());
auto adapter = std::move(*selected).value();
show_capabilities(adapter.limits());
opening = adapter.request_device(desc);
```

```cpp
// 设备阶段的一次事件
auto opened = opening.try_take();
if (!opened) return;
if (!opened->ok()) return report_and_stop(opened->error());
auto device = std::move(*opened).value();
start_compute(std::move(device));
```

每个请求在发起时保存描述和所需依赖。设备请求发起后可销毁局部 Adapter。
硬性要求在选择和启用时分别核对，不能满足则返回失败，不能交付降级设备。
从 `device.limits()` 读取实际启用限制。按条件请求一个适配器，不要求完整枚举。
需要呈现时另按[平台约束](../integration/window-platform.md)提前声明需求。
`device.default_queue()` 只借用默认队列。移动设备不改变身份，关闭后拒绝普通提交。

## 关闭和设备丢失

两个范围均沿用「开放 → 关闭中 → 已排空」。关闭请求幂等，状态不可逆。开放时即使没有工作也
不能报告已排空。设备丢失使受影响设备停止普通接纳并进入故障清理，不自动关闭其他设备。
已开始关闭的实例收到新请求时返回可取走的关闭错误，不启动原生操作。已交付 Adapter 也遵守此规则。
关闭快照保留本范围首个故障。实例关闭覆盖的子设备清理失败也须上报，普通请求被取消不算清理失败。
`close_status().error()` 使用 Caors 错误。`first_fault()` 保留本范围首次故障，
`device_lost()` 单独记录是否出现过丢失。若首个故障是 `admission_unknown`，即使之后丢失，
仍能判断原命令可能已执行，不能盲目重试。实例报告子设备故障时，其余开放设备可继续使用。
`completion_failed` 表示某项完成失败打断了队列前缀。首版每设备只有一条默认队列，
接纳不明或前缀断裂会关闭该设备，已接纳的独立工作继续结算。丢失时尚未交付的提交
统一失败，已交付结果保持原值。故障判断不读取日志。

重复观察保留故障，`report_once` 由应用去重。设备丢失不能伪造成功完成点。

| `error().failed()` | `drained()` | 宿主动作 |
|---|---|---|
| 否 | 否 | 关闭中继续推进，检查阻塞条件 |
| 是 | 否 | 保存故障，仍保留宿主设施并继续推进 |
| 否 | 是 | 对应范围正常排空，可结束该范围 |
| 是 | 是 | 清理已结束，向上层保留失败结果 |

`blocked_on()` 返回当前一个阻塞原因，不能用于枚举所有未决工作。
[关闭实现](../../../src/gpu/core/device.cpp)区分初始化 `initialization`、回调 `callback`、
执行 `execution`、清理 `cleanup` 和安全证明 `safety`。出现 `recording`、`frame_lease` 或
`mapping_lease` 时，检查未归还的录制、帧或映射。`none` 只表示没有报告具体阻塞原因，
判断能否释放设施仍须检查 `drained()`。见[关闭测试](../../../tests/unit/gpu/mock/completion.inc)。

`safety` 表示故障或接纳不明后仍缺少原生使用结束的证据。若已解除执行载荷，
但回调仍可能访问记录，`callback` 表示继续等待该回调。没有证据时不能按超时释放。
状态查询不驱动进度。设备局部关闭时宿主仍调用同一个 `instance.poll()`，
只对该设备检查 `device.close_status()`。其他设备的进度不得替代它的排空证据。
尚未归还的映射、录制、[帧租约](presentation-api.md#058059-帧上下文与租约)和呈现资格由调用方按契约结束。关闭中允许必要的归还操作。关闭单个窗口不触发设备关闭。

本地关闭与已经进入的调用必须判定先后。排空需覆盖[提交与退休](submission-retirement.md)
的全部安全条件。残留 Owner 或 Ref 不能再建立依赖，迟到析构不得访问已销毁的原生父对象。
设备 Owner 未显式关闭就析构时请求局部关闭，稳定记录留给 Instance。单台设备排空不授权释放共享宿主设施。
整体排空还须覆盖未交付的请求、所有子设备及仍能访问外部上下文的回调。
合法移交必须包含继续推进的责任和必要设施，仍依赖即将撤销的宿主设施时不得报告整体排空。

最后一个 Instance 由宿主持有直至整体排空。移动时连同推进责任一并移交。
提前销毁最后入口属于调用契约违例，不能承诺正常退出。析构不得隐式等待、强制释放仍可访问的
上下文或假报排空。实施前需验证违例时的安全保留和诊断。超时只报告未满足条件。
宿主暂停时不保证进度，恢复后继续原状态。页面消失或强制终止不能记作正常退出。

## 独立消费者复审

以下三项在 `de81e010` 复现，已按相同调用顺序复测。

- Chrome 中让可控 Promise 与 `GPUDevice.lost` 竞争，交付后注入 `unknown`。
  先关闭再推进曾漏报，先推进再关闭正常。修复后两种顺序排空时 Device 和 Instance
  均保留故障。这里只模拟通知，未使硬件丢失。正常主动销毁不记为故障。
- 同一显式 Adapter 在 Vulkan 可再次请求。WebGPU 进入原生创建后再次请求返回
  `request_issue::adapter_consumed`，此前的本地超限拒绝不消耗资格。调用方可从
  Instance 重新选择并核对能力，不能假定仍是同一设备。
- 对关闭入口发请求、空或移后请求取值、重复取值分别返回 `closed`、`empty`、
  `already_taken`。保留 Caors 通用错误码和阶段，具体处理依据 `request_error::issue`。

## 评审与验收边界

[独立消费者](../../../tests/backends/common/lifecycle.cpp)展示可编译的两条路径。
`queue.check(device, operation)` 校验设备归属、设备是否仍开放及通用队列支持的操作。
它不提交工作。资源上限见[设备可用范围](../../reference/gpu.md#设备可用范围)，窗口兼容性通过
`device_desc::required_surfaces` 另行指定。阻塞原因见[关闭和设备丢失](#关闭和设备丢失)，
覆盖要求见[验收矩阵](../diagnostics-testing.md)。

每轮按轮转顺序最多处理 32 个子请求。录制归还另行检查。原生实例一次最多有一个创建线程，
选择与创建之间允许取消。已经进入驱动的调用完成后再回收。浏览器使用单线程回调，
需要返回事件循环。未排空就销毁最后的 Instance 会输出诊断，尚不能安全销毁的记录可能
保留到进程退出。不得在后台调用或回调结束前卸载库。
