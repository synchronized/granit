<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Caors Async 需求规格：在 task 中直接等待第三方请求

**提交方** Granit · **接收方** caors-core · **规格版本** 1.0 · **状态** 上游 v0.19.0 已提供受控协议

## 目标与范围

让第三方库通过公开协议将自己的请求类型接入 `caors::task`。调用者可以直接等待一个
临时请求或显式移交一个具名请求，无需接触桥接对象。下方为需求提出时的目标表达式。

```cpp
auto opened = co_await instance.request_device();
auto request = device.request_buffer(desc);
auto created = co_await std::move(request);
```

Caors 负责受控转换、任务上下文、取消和恢复。第三方负责自身操作的推进和终态通知。
本需求可用模拟请求独立开发、测试和发布，无需 Granit、Gneiss、GPU 或新第三方依赖。

Granit 已为请求、提交观察者和回读提供[适配](../../../include/granit/integrations/caors/gpu_async.h)。
实际接入见[协程指南](../../guides/async.md#在-caors-协程中等待-gpu)和
[独立消费者](../../../tests/backends/common/async.cpp)。下文保留提出需求时的复现与候选协议。

## v0.18.0 的限制与最小复现

基线为 caors-core v0.18.0（a0373752）。在链接 `caors::async` 的 C++20 消费者中
单独编译以下翻译单元，无需运行。定义 `CONTROL` 验证内建等待路径。

```cpp
#include <caors/async/task.h>
#include <coroutine>

namespace example {
struct request {};
std::suspend_never operator co_await(request) noexcept { return {}; }
}

caors::task<void> probe() {
#ifdef CONTROL
  co_await caors::yield{};
#else
  co_await example::request{};
#endif
}
```

v0.18.0 的 `include/caors/async/task.h` 中，`promise_base::await_transform` 只接受
已知等待类型。Clang 对外部请求报告 `no matching member function for call to 'await_transform'`。
即使请求有标准等待运算符，编译器也先尝试上述转换。**此例没有显式接入新协议，
升级后仍应拒绝**。正向测试需另加符合协议的适配函数。

现有 `completion.h` 的 `make_unique_completion` 和 `unique_operation::observe()`
已经能桥接外部结果。缺口在于第三方无法直接接入等待表达式并取得当前任务所属作用域。

## 首版必需契约（P0）

| 编号 | 可观察行为 |
|---|---|
| A1 显式接入 | 第三方在自己的命名空间内声明适配。仅接受可转换为 Caors 支持的等待类型的请求。普通 awaiter、错误返回类型仍在编译期拒绝。已有内建重载保持原语义。 |
| A2 当前上下文 | 适配逻辑能在登记前取得当前任务的实际作用域，嵌套任务继承该归属。不得偷偷使用全局运行时或改挂根作用域。传入借用或提供协程内查询均可。 |
| A3 所有权 | 支持仅可移动的请求和可无异常移动的独占结果。临时对象在挂起期间有效。单消费者请求必须显式移交，拒绝隐式消费左值。一次等待只登记一次。 |
| A4 完成与恢复 | 复用 Caors 已有完成与恢复协议。立即完成可同步取值，实际挂起后按原等待点的执行器恢复。外部生产端无需持有裸协程句柄或直接调用 resume。 |
| A5 取消与排空 | 取消观察允许等待者先退出。已登记的外部生产者仍可报告终态，相关作用域在生产责任解除前不能排空。完成与取消竞争只交付一次。关闭后拒绝新登记，保留在途清理路径。 |
| A6 失败语义 | 区分登记失败、等待失败和领域错误，保留原始诊断。覆盖作用域关闭、分配失败、许可不足和取消。失败路径不遗留登记、许可或悬空引用。 |
| A7 消费边界 | 通过公开头与现有 Async 目标消费，第三方不访问 Caors 私有 promise 或运行时状态。保持既有异常配置和平台支持，不要求启动额外线程或阻塞事件循环。 |

## 候选协议

建议在 `await_transform` 中按约束查找第三方命名空间的 ADL 函数，首版只接收
按值返回的 `caors::task<R>`。函数名和具体约束由 Caors 维护者确定。

```cpp
namespace example {
template<class T>
caors::task<wait_result<T>> caors_as_task(caors::scope& owner, request<T> input);
}
```

`request<T>` 和 `wait_result<T>` 均由示例库定义。适配函数按值接收独占请求，
避免惰性协程将临时对象的右值引用保存在帧内。转换结果也要按值返回，避免悬空。
若直接传入作用域，则无需额外增加 `this_coro::scope`。不要放行任意 awaiter。

建议用以下流程验证该协议。

1. 适配函数调用 `make_unique_completion<domain_result<T>>(owner)`。登记失败直接
   返回原始 `submit_error`，由适配方释放已移入的请求。
2. 成功后将请求和生产端移给模拟设备，等待端执行
   `co_await std::move(operation).observe()`。模拟设备独立持有生产端直至终态。
3. 模拟设备由测试显式推进，调用 `try_set_value` 交付领域结果。适配方保留
   `operation_failure` 与领域错误的区别。Caors 无需定义统一的第三方错误枚举。

**后续优化（P1）** 记录相对直接观察的分配次数与恢复开销。若额外子协程帧成本明显，
再评估直接适配受控观察操作。首版不要求零分配。

## 独立验收

使用假设备、手动执行器和可控完成信号。用显式步骤控制交错，不靠 sleep 判定结果。

| 用例 | 通过条件 |
|---|---|
| 编译边界 | 显式接入的临时请求、移动后的具名请求可等待。未接入类型、错误适配返回值和独占左值不可等待。已有 task、yield、observe 正常。 |
| 结果交付 | 分别在等待前和挂起后完成，验证独占结果、领域失败和析构次数。重复完成不能重复唤醒。 |
| 归属与恢复 | 在非根作用域中嵌套等待。由另一执行器完成后，仅推进原执行器才能继续挂起的任务。验证作用域归属及许可归还。 |
| 取消交错 | 分别控制先取消、先完成、取消与完成竞争。等待者只结束一次，迟到完成无悬空访问，生产端释放后可排空。 |
| 关闭与失败 | 关闭前登记、关闭后登记、无续体许可和可注入的分配失败分别验证。检查错误类别以及最终在途数量。 |
| 安装消费 | 桌面及 Emscripten 的独立 C++20 消费者只用安装后的公共接口。Web 分轮推进并让出事件循环。记录构建配置、运行结果及未覆盖项。 |

交付请附公开接口说明、最小消费者、正反向编译检查和运行测试结果，并标注可供下游
锁定的版本或提交。若需要修改既有等待语义或 ABI，请先说明影响及兼容策略。

## Granit 后续责任

Granit 负责将实际请求接入协议，在 `instance.poll()` 推进时交付终态，保留普通
`try_take()` 路径，并验证取消观察不撤回已接纳的 GPU 工作。提交观察与回读仍需分别
验证。开发期 `gpu_async` 的替换及真实 Vulkan、WebGPU 验收均由 Granit 完成。
