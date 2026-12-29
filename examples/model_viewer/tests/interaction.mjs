// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 在浏览器退出采样后计算，排除首尾不完整的区间。每次画布提交才划分一帧。
export function summarize(events) {
  const intervals = [];
  const offscreenCounts = {};
  const pending = new Set();
  const starts = [];
  let peakPending = 0, overlapping = 0;
  let submitted = false, canvasWait, first, overlap;
  let previous, count = 0;
  for (const [time, kind, id] of events) {
    if (kind === 'wait') {
      pending.add(id);
      peakPending = Math.max(peakPending, pending.size);
      // 当前后端每次提交后立即登记一次队列通知，不能把后面的上传通知算到画布上。
      if (submitted) canvasWait = id;
      submitted = false;
    }
    if (kind === 'done' || kind === 'failed') pending.delete(id);
    if (kind === 'firstBuffer' && previous !== undefined && first === undefined) {
      first = time - previous;
      overlap = pending.has(canvasWait);
    }
    if (kind === 'offscreen') {
      submitted = false;
      ++count;
    }
    if (kind !== 'canvas') continue;
    if (previous !== undefined) {
      intervals.push(time - previous);
      offscreenCounts[count] = (offscreenCounts[count] ?? 0) + 1;
      if (first !== undefined && canvasWait !== undefined) {
        starts.push(first);
        if (overlap) ++overlapping;
      }
    }
    submitted = true;
    canvasWait = first = undefined;
    previous = time;
    count = 0;
  }
  const frames = intervals.length;
  if (!frames) throw Error('缩放期间画布提交不足两次，无法比较帧间隔');
  intervals.sort((a, b) => a - b);
  const percentile = p => intervals[Math.ceil(frames * p) - 1];
  const summary = {frames, offscreenCounts, p50Ms: percentile(.5), p95Ms: percentile(.95)};
  if (starts.length) {
    starts.sort((a, b) => a - b);
    summary.pipeline = {samples: starts.length, overlapping, peakPending,
                        firstBufferP50Ms: starts[Math.ceil(starts.length / 2) - 1]};
  }
  return summary;
}

// 同一次提交内同名绘制先求和。任一时间戳无效时整次提交不参与统计。
export function summarizePasses(samples) {
  const submissions = new Map();
  for (const [id, ns, name] of samples) {
    if (!Number.isSafeInteger(id) || id < 1 || !Number.isSafeInteger(ns) || !name)
      throw Error('GPU 时间戳记录格式错误');
    if (!submissions.has(id)) submissions.set(id, new Map());
    const frame = submissions.get(id);
    if (ns < 0) submissions.set(id, null);
    else if (frame) frame.set(name, (frame.get(name) ?? 0) + ns);
  }
  const totals = [];
  const passes = new Map();
  for (const frame of submissions.values()) {
    if (!frame) continue;
    let sum = 0;
    for (const [name, ns] of frame) {
      if (!passes.has(name)) passes.set(name, []);
      passes.get(name).push(ns);
      sum += ns;
    }
    totals.push(sum);
  }
  if (!totals.length) throw Error('未收到有效 GPU 时间戳');
  function stats(values) {
    values.sort((a, b) => a - b);
    const ms = p => values[Math.ceil(values.length * p) - 1] / 1e6;
    return {count: values.length, p50Ms: ms(.5), p95Ms: ms(.95)};
  }
  return {
    invalid: submissions.size - totals.length,
    total: stats(totals),
    passes: Object.fromEntries(Array.from(passes, ([name, values]) => [name, stats(values)]))
  };
}
