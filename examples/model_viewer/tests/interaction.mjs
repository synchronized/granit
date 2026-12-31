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
  if (!frames) throw Error('交互期间画布提交不足两次，无法比较帧间隔');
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
  return {
    invalid: submissions.size - totals.length,
    total: stats(totals),
    passes: Object.fromEntries(Array.from(passes, ([name, values]) => [name, stats(values)]))
  };
}

function stats(values) {
  values.sort((a, b) => a - b);
  const ms = p => values[Math.ceil(values.length * p) - 1] / 1e6;
  return {count: values.length, p50Ms: ms(.5), p95Ms: ms(.95)};
}

// 每行首项为推进次数，随后按阶段记录回调内外的纳秒数，末尾可附无任务回调次数。
export function summarizeCpu(rows) {
  const names = ['between', 'ui', 'forward', 'graph', 'resources', 'present'];
  if (!rows.length) throw Error('未收到完整的主线程时序');
  const columns = 1 + names.length * 2;
  const hasIdle = rows[0].length === columns + 1;
  for (const row of rows) {
    if (row.length !== columns + Number(hasIdle) || (hasIdle && row.at(-1) > row[0]) ||
        row.some(n => !Number.isSafeInteger(n) || n < 0))
      throw Error('主线程时序格式错误');
  }
  const sum = values => values.reduce((a, b) => a + b, 0);
  const summary = (values) => ({
    active: stats(values.map(([a]) => a)),
    gap: stats(values.map(([, b]) => b)),
    elapsed: stats(values.map(([a, b]) => a + b))
  });
  const totals = rows.map(row => [1, 2].map(k => sum(names.map((_, i) => row[2 * i + k]))));
  const ticks = rows.map(row => row[0]).sort((a, b) => a - b);
  return {
    ticksPerFrame: sum(ticks) / ticks.length,
    idlePerFrame: hasIdle ? sum(rows.map(row => row.at(-1))) / rows.length : null,
    ticksP95: ticks[Math.ceil(ticks.length * .95) - 1],
    ticksMax: ticks.at(-1),
    total: summary(totals),
    phases: Object.fromEntries(names.map((name, i) =>
      [name, summary(rows.map(row => row.slice(1 + 2 * i, 3 + 2 * i)))]))
  };
}

// 同帧合并的移动共享提交时间，每次移动都从各自的派发时刻计时。
export function summarizeDrag(events) {
  const moves = [], camera = [], render = [], total = [], refresh = [];
  const dispatch = [];
  const intervening = [];
  let canvases = 0;
  let sampled = 0, submitted = 0, merged = 0, snapshot;
  for (const [time, kind, id] of events) {
    // 每次移动只匹配包含该输入的画布提交之后的首个刷新回调。
    if (kind === 'refresh') {
      while (refresh.length < submitted)
        refresh.push(time - moves[refresh.length]);
    }
    if (kind === 'move') {
      if (id !== moves.length + 1) throw Error('拖动编号不连续');
      moves.push(time);
      intervening.push(canvases);
    }
    if (kind === 'dispatched') {
      if (id !== moves.length || id !== dispatch.length + 1 || time < moves[id - 1])
        throw Error('派发结束标记无效');
      dispatch.push(time - moves[id - 1]);
    }
    if (kind === 'orbit') {
      if (!Number.isSafeInteger(id) || id < 1 || id < sampled || id > moves.length)
        throw Error('相机输入编号无效');
      sampled = id;
      snapshot = time;
    }
    if (kind !== 'canvas') continue;
    ++canvases;
    if (sampled === submitted) continue;
    merged += sampled - submitted - 1;
    while (submitted < sampled) {
      intervening[submitted] = canvases - 1 - intervening[submitted];
      const sent = moves[submitted++];
      camera.push(snapshot - sent);
      render.push(time - snapshot);
      total.push(time - sent);
    }
  }
  if (!submitted || submitted !== moves.length) throw Error('未提交最后一次拖动');
  if (dispatch.length && (dispatch.length !== submitted || dispatch.some((d, i) => d > camera[i])))
    throw Error('派发时序不完整或晚于相机采样');
  const distribution = times => stats(times.map(t => t * 1e6));
  const detail = i => ({move: i + 1, toCameraMs: camera[i], toSubmitMs: render[i],
                        ...(dispatch.length ? {dispatchMs: dispatch[i],
                          afterDispatchMs: camera[i] - dispatch[i]} : {}),
                        staleSubmits: intervening[i]});
  const maxMs = Math.max(...total);
  return {merged, firstMs: total[0], first: detail(0), worst: detail(total.indexOf(maxMs)),
          maxMs, ...distribution(total),
          nextRefresh: refresh.length ? distribution(refresh) : null,
          toCamera: distribution(camera), toSubmit: distribution(render)};
}
