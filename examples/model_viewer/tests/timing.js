// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 只观察加载，不读回像素。动画回调间隔与浏览器长任务分别记录。
(() => {
  const start = performance.now();
  const elapsed = () => Math.round(performance.now() - start);
  const marks = {};
  const gaps = [];
  const tasks = [];
  const report = body => fetch('/result', {method: 'POST', body});
  Module.printErr = text => report('ERROR ' + text);
  window.addEventListener('error', event => Module.printErr(event.message));
  window.addEventListener('unhandledrejection', event => Module.printErr(event.reason));
  const record = entries => {
    for (const entry of entries) {
      if (entry.startTime >= start && entry.startTime - start <= (marks.ready ?? Infinity))
        tasks.push([Math.round(entry.startTime - start), Math.round(entry.duration)]);
    }
  };
  const observer = new PerformanceObserver(list => record(list.getEntries()));
  observer.observe({type: 'longtask'});
  let previous;
  function frame() {
    const now = performance.now();
    if (previous !== undefined && now - previous > 50)
      gaps.push([Math.round(previous - start), Math.round(now - previous)]);
    previous = now;
    if (marks.ready === undefined) requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);

  // 记录请求开始与完成，异步等待可能与其他阶段重叠。
  for (const [prototype, method] of [[GPU.prototype, 'requestAdapter'],
                                    [GPUAdapter.prototype, 'requestDevice']]) {
    const request = prototype[method];
    prototype[method] = function(...args) {
      marks[method] = elapsed();
      const pending = request.apply(this, args);
      pending.then(() => { marks[method + 'Done'] = elapsed(); }, () => {});
      return pending;
    };
  }
  const current = GPUCanvasContext.prototype.getCurrentTexture;
  GPUCanvasContext.prototype.getCurrentTexture = function(...args) {
    const texture = current.apply(this, args);
    marks.canvasAcquired ??= elapsed();
    return texture;
  };
  const submit = GPUQueue.prototype.submit;
  GPUQueue.prototype.submit = function(...args) {
    marks.firstSubmit ??= elapsed();
    if (marks.canvasAcquired !== undefined) marks.firstCanvasSubmit ??= elapsed();
    return submit.apply(this, args);
  };
  const print = Module.print;
  Module.print = text => {
    print(text);
    if (text.startsWith('mip-us ')) marks.mipWorkMs = Number(text.slice(7)) / 1000;
    if (text.includes('正在加载模型')) marks.model = elapsed();
    if (text.includes('正在加载贴图')) marks.textures = elapsed();
    if (text.includes('拖动旋转')) {
      marks.ready = elapsed();
      canvas.dispatchEvent(new KeyboardEvent('keydown', {
        key: 'Escape', code: 'Escape', keyCode: 27, bubbles: true
      }));
    }
    if (text.includes('已关闭')) {
      record(observer.takeRecords());
      observer.disconnect();
      if (marks.ready === undefined) return Module.printErr('查看器提前退出');
      report('DONE ' + JSON.stringify({marks, gaps, tasks}));
    }
  };
})();
