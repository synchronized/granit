// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

import assert from 'node:assert/strict';
import {test} from 'node:test';
import {summarize, summarizeCpu, summarizeDrag, summarizePasses} from './interaction.mjs';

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

test('相机采样后到达的移动延至下一帧，同一输入只统计一次', () => {
  const result = summarizeDrag([
    [0, 'move', 1], [2, 'orbit', 1], [3, 'move', 2], [7, 'canvas'],
    [8, 'orbit', 1], [9, 'canvas'], [10, 'move', 3], [11, 'orbit', 3], [14, 'canvas']
  ]);
  assert.equal(result.firstMs, 7);
  assert.equal(result.count, 3);
  assert.equal(result.merged, 1);
  assert.equal(result.p50Ms, 7);
  assert.equal(result.maxMs, 11);
  assert.equal(result.toCamera.p95Ms, 8);
  assert.equal(result.toSubmit.p95Ms, 5);
});

test('首次和最慢移动分开归因，只统计派发后仍沿用旧视角的画布提交', () => {
  const result = summarizeDrag([
    [0, 'canvas'], [1, 'move', 1], [2, 'canvas'], [3, 'orbit', 1], [5, 'canvas'],
    [6, 'move', 2], [7, 'offscreen'], [8, 'move', 3], [9, 'orbit', 3], [16, 'canvas']
  ]);
  assert.deepEqual(result.first, {move: 1, toCameraMs: 2, toSubmitMs: 2, staleSubmits: 1});
  assert.deepEqual(result.worst, {move: 2, toCameraMs: 3, toSubmitMs: 7, staleSubmits: 0});
  assert.equal(result.merged, 1);
});

test('刷新耗时排除提交前的回调，合并输入分别计时，末尾缺少回调时不推算', () => {
  const result = summarizeDrag([
    [0, 'move', 1], [2, 'move', 2], [3, 'orbit', 2], [4, 'refresh'], [6, 'canvas'],
    [10, 'refresh'], [12, 'refresh'], [13, 'move', 3], [14, 'orbit', 3], [15, 'canvas']
  ]);
  assert.deepEqual(result.nextRefresh, {count: 2, p50Ms: 8, p95Ms: 10});
});

test('首次按下和移动的同步派发耗时与后续等待分开，合并输入按各自编号归因', () => {
  const events = [[0, 'move', 1], [3, 'dispatched', 1], [4, 'move', 2],
                  [5, 'dispatched', 2], [6, 'orbit', 2], [8, 'canvas']];
  const result = summarizeDrag(events);
  assert.equal(result.first.dispatchMs, 3);
  assert.equal(result.first.afterDispatchMs, 3);
  assert.equal(result.firstMs, 8);
  assert.throws(() => summarizeDrag(events.filter(e => e[0] !== 5)), /派发时序/);
  assert.throws(() => summarizeDrag(events.filter(e => e[0] !== 3)), /标记无效/);
});

test('拒绝无法对应输入的相机编号和未提交的末次移动', () => {
  assert.throws(() => summarizeDrag([[0, 'orbit', 1]]), /编号无效/);
  assert.throws(() => summarizeDrag([[0, 'move', 2]]), /不连续/);
  assert.throws(() => summarizeDrag([[0, 'move', 1], [1, 'orbit', 1]]), /未提交/);
});
