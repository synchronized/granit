// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 在浏览器退出采样后计算，排除首尾不完整的区间。每次画布提交才划分一帧。
export function summarize(events) {
  const intervals = [];
  const offscreenCounts = {};
  let previous, count = 0;
  for (const [time, kind] of events) {
    if (kind === 'offscreen') ++count;
    if (kind !== 'canvas') continue;
    if (previous !== undefined) {
      intervals.push(time - previous);
      offscreenCounts[count] = (offscreenCounts[count] ?? 0) + 1;
    }
    previous = time;
    count = 0;
  }
  const frames = intervals.length;
  if (!frames) throw Error('缩放期间画布提交不足两次，无法比较帧间隔');
  intervals.sort((a, b) => a - b);
  const percentile = p => intervals[Math.ceil(frames * p) - 1];
  return {frames, offscreenCounts, p50Ms: percentile(.5), p95Ms: percentile(.95)};
}
