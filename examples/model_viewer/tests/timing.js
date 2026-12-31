// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 不读回像素。加载阶段的动画回调间隔与浏览器长任务分别记录。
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
  const profile = location.search === '?gpu-profile';
  if (profile) {
    Module.arguments = ['--gpu-profile'];
    marks.passes = [];
  }
  const spaced = location.search === '?drag-spaced';
  const late = spaced || location.search === '?drag-late';
  const drag = late || location.search === '?drag-profile';
  const cpu = drag || location.search === '?cpu-profile';
  if (cpu) {
    Module.arguments = ['--cpu-profile'];
    marks.cpuFrames = [];
  }
  const interaction = cpu || profile || location.search === '?interaction';
  // 后台页会节流甚至暂停动画回调，不能与前台交互采样混用。
  function checkVisible() {
    if (interaction && marks.ready !== undefined && marks.interactionMs === undefined && document.hidden)
      Module.printErr('交互采样期间页面不可见');
  }
  document.addEventListener('visibilitychange', checkVisible);
  const submissions = [];
  const events = [];
  const mark = (kind, id) => {
    if (interaction && marks.ready !== undefined && marks.interactionMs === undefined)
      events.push([performance.now() - start - marks.ready, kind, id]);
  };
  if (interaction) {
    // 只旁听应用原有的队列通知，不插入额外等待。通知延迟包含浏览器调度时间。
    let sequence = 0;
    const done = GPUQueue.prototype.onSubmittedWorkDone;
    GPUQueue.prototype.onSubmittedWorkDone = function(...args) {
      const pending = done.apply(this, args);
      if (marks.ready === undefined) return pending;
      const id = ++sequence;
      mark('wait', id);
      pending.then(() => mark('done', id), () => mark('failed', id));
      return pending;
    };
    marks.events = events;
    // 仅统计完整加载后的交互，排除首批资源和贴图上传。
    const creations = marks.creations = {};
    for (const method of ['createBuffer', 'createTexture', 'createTextureView', 'createBindGroup',
                          'createShaderModule', 'createRenderPipeline', 'createRenderPipelineAsync']) {
      const prototype = method === 'createTextureView' ? GPUTexture.prototype : GPUDevice.prototype;
      const name = method === 'createTextureView' ? 'createView' : method;
      const create = prototype[name];
      creations[method] = 0;
      prototype[name] = function(...args) {
        if (marks.ready !== undefined) {
          if (!preparing && method === 'createBuffer') {
            mark('firstBuffer');
            preparing = true;
          }
          ++creations[method];
        }
        return create.apply(this, args);
      };
    }
  }
  let acquired = false, last;
  let preparing = false;
  const current = GPUCanvasContext.prototype.getCurrentTexture;
  GPUCanvasContext.prototype.getCurrentTexture = function(...args) {
    const texture = current.apply(this, args);
    acquired = true;
    marks.canvasAcquired ??= elapsed();
    return texture;
  };
  const submit = GPUQueue.prototype.submit;
  GPUQueue.prototype.submit = function(...args) {
    marks.firstSubmit ??= elapsed();
    if (marks.canvasAcquired !== undefined) marks.firstCanvasSubmit ??= elapsed();
    const result = submit.apply(this, args);
    mark(acquired ? 'canvas' : 'offscreen');
    if (interaction && acquired && marks.ready !== undefined) {
      preparing = false;
      submissions.push(elapsed() - marks.ready);
      // 只比较完整的头盔缩放帧。阴影外还有新纹理时，前批可能仍在途，图内分配不能复用。
      const now = marks.creations;
      // 时间戳采集为每次画布提交额外创建查询解析缓冲和回读缓冲。
      if (last && now.createTexture - last.createTexture <= 1 &&
          (now.createBuffer - last.createBuffer > (profile ? 7 : 5) ||
           now.createBindGroup - last.createBindGroup > 3))
        Module.printErr('交互期间重复创建缓冲或绑定组 ' + JSON.stringify({last, now}));
      last = {...now};
    }
    acquired = false;
    return result;
  };
  const exit = () => canvas.dispatchEvent(new KeyboardEvent('keydown', {
    key: 'Escape', code: 'Escape', keyCode: 27, bubbles: true
  }));
  // 按浏览器刷新节奏注入移动或缩放，记录真正取得画布之后的提交。
  let ticks = 0, refreshes = 0;
  function interact() {
    mark('refresh');
    const t = elapsed() - marks.ready;
    if (drag ? ticks >= orbitDrag.steps + 5 : t >= 5000) {
      if (drag && events.filter(([, kind]) => kind === 'move').length !== orbitDrag.steps)
        return Module.printErr('未完成全部拖动事件派发');
      marks.interactionMs = t;
      marks.canvasSubmits = submissions;
      if (!submissions.length) return Module.printErr('交互期间无画布提交');
      return exit();
    }
    if (drag) {
      // 每隔一次刷新派发，覆盖上一帧采样后到达、下一帧没有后续输入的情况。
      if (spaced && ticks < orbitDrag.steps && refreshes++ % 2)
        return requestAnimationFrame(interact);
      if (ticks < orbitDrag.steps) {
        const index = ticks;
        const move = () => {
          mark('move', index + 1);
          orbitDrag.move(index);
          mark('dispatched', index + 1);
        };
        // 延后派发，覆盖相机已采样、当前帧尚在准备的情况。计时从实际派发开始。
        if (late) setTimeout(move, 4);
        else move();
      } else if (ticks === orbitDrag.steps) orbitDrag.release();
      ++ticks;
    } else canvas.dispatchEvent(new WheelEvent('wheel', {
      deltaY: Math.sin(t / 300) * 10, clientX: 500, clientY: 250, bubbles: true
    }));
    requestAnimationFrame(interact);
  }
  const print = Module.print;
  Module.print = text => {
    if (cpu && text.startsWith('cpu-orbit ')) {
      if (drag) mark('orbit', Number(text.slice(10)));
      return;
    }
    if (cpu && text.startsWith('cpu-wake ')) {
      const [, waits, timeouts] = text.split(' ').map(Number);
      if (!Number.isSafeInteger(waits) || !Number.isSafeInteger(timeouts) ||
          waits < timeouts || timeouts < 0)
        return Module.printErr('无效的唤醒统计');
      marks.wakeups = {waits, timeouts};
      return;
    }
    if (cpu && text.startsWith('cpu-frame ')) {
      if (marks.ready !== undefined && marks.interactionMs === undefined)
        marks.cpuFrames.push(text.trim().split(/ +/).slice(1).map(Number));
      return;
    }
    if (profile && text === 'gpu-profile unavailable')
      return Module.printErr('当前设备或构建不支持 GPU 时间戳');
    if (profile && text.startsWith('gpu-pass ')) {
      const [, frame, ns, ...name] = text.split(' ');
      marks.passes.push([Number(frame), Number(ns), name.join(' ')]);
      return;
    }
    print(text);
    if (text.startsWith('mip-us ')) marks.mipWorkMs = Number(text.slice(7)) / 1000;
    if (text.includes('正在加载模型')) marks.model = elapsed();
    if (text.includes('正在加载贴图')) marks.textures = elapsed();
    if (text.includes('拖动旋转')) {
      marks.ready = elapsed();
      checkVisible();
      if (interaction) requestAnimationFrame(interact);
      else exit();
    }
    if (text.includes('已关闭')) {
      record(observer.takeRecords());
      observer.disconnect();
      if (marks.ready === undefined) return Module.printErr('查看器提前退出');
      report('DONE ' + JSON.stringify({marks, gaps, tasks}));
    }
  };
})();
