// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

import assert from 'node:assert/strict';
import {test} from 'node:test';
import {summarize} from './interaction.mjs';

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
