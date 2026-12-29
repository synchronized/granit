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
