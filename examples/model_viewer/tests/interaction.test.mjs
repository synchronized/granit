// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

import assert from 'node:assert/strict';
import {test} from 'node:test';
import {summarize, summarizeCpu, summarizePasses} from './interaction.mjs';

test('只统计完整帧，跨帧通知和刷新不增加提交次数', () => {
  const events = [
    [0, 'offscreen'], [1, 'canvas'], [3, 'offscreen'], [4, 'wait', 1], [6, 'offscreen'],
    [31, 'canvas'], [32, 'done', 1], [35, 'refresh'], [41, 'canvas'],
    [42, 'offscreen'], [44, 'offscreen'], [61, 'canvas'], [62, 'offscreen']
  ];
  assert.deepEqual(summarize(events), {
    frames: 3, offscreenCounts: {0: 1, 2: 2}, p50Ms: 20, p95Ms: 30
  });
});

test('单次提交没有可测间隔', () => {
  assert.throws(() => summarize([[0, 'canvas']]), /不足两次/);
});

test('只配对上一帧的画布通知，排除未完成的尾帧', () => {
  const events = [
    [0, 'canvas'], [0, 'wait', 1], [2, 'firstBuffer'], [3, 'offscreen'], [3, 'wait', 2],
    [4, 'done', 1], [10, 'canvas'], [10, 'wait', 3], [11, 'failed', 3], [14, 'firstBuffer'],
    [15, 'done', 2], [20, 'canvas'], [20, 'wait', 4], [21, 'firstBuffer']
  ];
  assert.deepEqual(summarize(events).pipeline, {
    samples: 2, overlapping: 1, peakPending: 2, firstBufferP50Ms: 2
  });
});

test('按提交累加同名通道，保留零耗时，剔除不完整的时间戳', () => {
  const result = summarizePasses([
    [1, 1000000, 'opaque'], [1, 2000000, 'opaque'], [1, 500000, 'shadow'],
    [2, 0, 'opaque'], [3, 4000000, 'opaque'], [3, -1, 'shadow'], [3, 1, 'canvas']
  ]);
  assert.equal(result.invalid, 1);
  assert.deepEqual(result.total, {count: 2, p50Ms: 0, p95Ms: 3.5});
  assert.deepEqual(result.passes.opaque, {count: 2, p50Ms: 0, p95Ms: 3});
  assert.equal(result.passes.shadow.count, 1);
  assert.throws(() => summarizePasses([]), /未收到/);
  assert.throws(() => summarizePasses([[1, -1, 'opaque']]), /未收到/);
  assert.throws(() => summarizePasses([[0, 1, 'opaque']]), /格式错误/);
});

test('按帧计算回调内外时间，再计算百分位', () => {
  const result = summarizeCpu([
    [3, 0, 7000000, 0, 0, 2000000, 1000000, 0, 0, 0, 0, 0, 0],
    [7, 0, 1000000, 0, 0, 7000000, 0, 500000, 0, 0, 0, 0, 0]
  ]);
  assert.equal(result.ticksPerFrame, 5);
  assert.equal(result.total.elapsed.p50Ms, 8.5);
  assert.equal(result.total.active.p95Ms, 7.5);
  assert.equal(result.phases.forward.elapsed.p50Ms, 3);
  assert.equal(result.phases.between.gap.p95Ms, 7);
  assert.throws(() => summarizeCpu([]), /未收到/);
  assert.throws(() => summarizeCpu([[1, 0]]), /格式错误/);
  assert.throws(() => summarizeCpu([Array(13).fill(-1)]), /格式错误/);
});

test('快速推进次数超过 512 时保留峰值，单帧尖峰不抬高二十帧的 P95', () => {
  const rows = Array.from({length: 20}, (_, i) => [i === 0 ? 1030 : 90, ...Array(12).fill(0)]);
  const result = summarizeCpu(rows);
  assert.equal(result.ticksPerFrame, 137);
  assert.equal(result.ticksP95, 90);
  assert.equal(result.ticksMax, 1030);
  assert.equal(result.idlePerFrame, null);
});

test('统计没有执行任务的回调，拒绝越界计数与混合格式', () => {
  const first = [3, ...Array(12).fill(0), 2];
  const second = [5, ...Array(12).fill(0), 4];
  assert.equal(summarizeCpu([first, second]).idlePerFrame, 3);
  assert.throws(() => summarizeCpu([[1, ...Array(12).fill(0), 2]]), /格式错误/);
  assert.throws(() => summarizeCpu([first, second.slice(0, -1)]), /格式错误/);
});
