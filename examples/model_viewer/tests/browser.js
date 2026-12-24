// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 由回归宿主在 Emscripten 脚本前注入，直接读取提交后的 Canvas，不保存图像。
(() => {
  const report = body => fetch('/result', {method: 'POST', body});
  const cancel = location.search === '?cancel';
  const exit = () => canvas.dispatchEvent(new KeyboardEvent('keydown', {
    key: 'Escape', code: 'Escape', keyCode: 27, bubbles: true
  }));
  let requested = false, previous, changed = 0, brown = 0;
  window.addEventListener('error', e => report('ERROR ' + e.message));
  window.addEventListener('unhandledrejection', e => report('ERROR ' + e.reason));
  let prepared = false, ready = false;
  const print = Module.print;
  Module.printErr = text => report('ERROR ' + text);
  Module.print = text => {
    print(text);
    if (text.includes('网格和材质 6/6')) prepared = true;
    if (text.includes('拖动旋转')) ready = prepared;
    if (!text.includes('已关闭')) return;
    if (cancel && requested) report('DONE cancelled and drained');
    else if (!cancel && ready && changed > 1000) report('DONE drained ' + brown + ' warm, ' + changed + ' changed');
    else report('ERROR unexpected shutdown');
  };
  if (cancel) {
    const open = GPU.prototype.requestAdapter;
    GPU.prototype.requestAdapter = function(...args) {
      const result = open.apply(this, args);
      requested = true;
      exit();
      return result;
    };
    return;
  }

  const read = document.createElement('canvas');
  read.width = 768;
  read.height = 512;
  const ctx = read.getContext('2d', {willReadFrequently: true});
  const submit = GPUQueue.prototype.submit;
  GPUQueue.prototype.submit = function(...args) {
    submit.apply(this, args);
    queueMicrotask(() => {
      if (changed > 1000) return;
      ctx.drawImage(canvas, 0, 0);
      const pixels = ctx.getImageData(260, 80, 388, 352).data;
      let warm = 0, delta = 0;
      for (let i = 0; i < pixels.length; i += 4) {
        if (pixels[i] > pixels[i + 2] + 15) warm++;
        if (previous && Math.abs(pixels[i] - previous[i]) > 8) delta++;
      }
      if (warm < 1000) return;
      if (!previous) {
        brown = warm;
        previous = pixels;
        canvas.dispatchEvent(new WheelEvent('wheel', {
          deltaY: -240, clientX: 500, clientY: 250, bubbles: true
        }));
      } else if (delta > 1000) {
        changed = delta;
        exit();
      }
    });
  };
})();
