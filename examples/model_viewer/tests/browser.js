// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 由回归宿主在 Emscripten 脚本前注入，直接读取提交后的 Canvas，不保存图像。
(() => {
  const report = body => fetch('/result', {method: 'POST', body});
  const corrupt = location.search === '?corrupt';
  const material = location.search === '?material';
  const drag = location.search === '?drag-check';
  const input = drag || location.search === '?input-profile';
  const sampleCount = drag ? orbitDrag.steps : 24;
  const samples = [], phases = [];
  let sentAt, dispatched, lastOffscreenAt, lastInput, settled = 0;
  function move() {
    sentAt = performance.now();
    injected = true;
    orbitDrag.move(samples.length);
    dispatched = performance.now();
  }
  let blended = false;
  // 只替换当前页面收到的 JSON，几何和贴图仍经由实际服务器读取。
  const blendScene = async response => {
    const scene = await response.json();
    scene.extensionsUsed = [...new Set([...(scene.extensionsUsed || []), 'KHR_texture_transform'])];
    for (const mesh of scene.meshes) {
      for (const primitive of mesh.primitives) {
        const mat = scene.materials[primitive.material];
        if (mat.name !== 'LensesMat' && mat.name !== 'HoseMat') continue;
        mat.alphaMode = mat.name === 'LensesMat' ? 'BLEND' : 'MASK';
        mat.doubleSided = true;
        const pbr = mat.pbrMetallicRoughness;
        pbr.baseColorFactor = [1, 1, 1, .65];
        primitive.attributes.TEXCOORD_1 = primitive.attributes.TEXCOORD_0;
        pbr.baseColorTexture.extensions = {
          KHR_texture_transform: {texCoord: 1, offset: [.25, 0], rotation: .5}
        };
      }
    }
    return new Response(JSON.stringify(scene));
  };
  if (material) {
    for (const method of ['createRenderPipeline', 'createRenderPipelineAsync']) {
      const create = GPUDevice.prototype[method];
      GPUDevice.prototype[method] = function(desc) {
        const buffers = desc.vertex.buffers || [];
        if (buffers[1]?.attributes.some(a => a.shaderLocation === 4) &&
            desc.fragment?.targets[0]?.blend?.color.srcFactor === 'src-alpha') blended = true;
        return create.call(this, desc);
      };
    }
  }
  const duringDecode = location.search === '?decode';
  const duringUpload = location.search === '?upload';
  const hdr = location.search === '?hdr' || location.search === '?cancel-hdr';
  if (hdr) Module.arguments = ['/assets/FlightHelmet/glTF/FlightHelmet.gltf', '/sky.hdr'];
  let hdrRead = false;
  const stopAt = {'?cancel-hdr': '.hdr', '?scene': '.gltf', '?buffer': '.bin', '?read': '.png'}[location.search];
  const duringRead = Boolean(stopAt);
  const missing = location.search === '?missing';
  const early = location.search === '?early';
  const cancelBatch = location.search === '?cancel-batch';
  const cancelProgress = cancelBatch || location.search === '?cancel-progress';
  let released = false;
  // 操作编号按 viewer_decoder::module 的声明顺序从 1 开始。
  const cancelOp = {'?bake': 2, '?inspect': 3, '?mesh': 4}[location.search];
  const jobs = [];
  const cancel = cancelOp || duringRead || early || location.search === '?cancel' || duringDecode || duringUpload;
  let copying = false, skipped = false;
  const exit = () => canvas.dispatchEvent(new KeyboardEvent('keydown', {
    key: 'Escape', code: 'Escape', keyCode: 27, bubbles: true
  }));
  let requested = false, previous, changed = 0, brown = 0;
  window.addEventListener('error', e => report('ERROR ' + e.message));
  window.addEventListener('unhandledrejection', e => report('ERROR ' + e.reason));
  let ready = false, images = 0, sky = false, preview = false;
  if (input) document.addEventListener('visibilitychange', () => {
    if (ready && samples.length < sampleCount && document.hidden)
      report('ERROR input profiling requires a visible page');
  });
  // 默认头盔完成加载后的缩放只改变相机。直接观察后端创建，避免用机器相关的帧率门槛。
  let staticGroups = 0;
  if (!location.search) {
    const createGroup = GPUDevice.prototype.createBindGroup;
    GPUDevice.prototype.createBindGroup = function(...args) {
      if (settled === 1) ++staticGroups;
      return createGroup.apply(this, args);
    };
    for (const method of ['createShaderModule', 'createRenderPipeline', 'createRenderPipelineAsync']) {
      const create = GPUDevice.prototype[method];
      GPUDevice.prototype[method] = function(...args) {
        if (ready) report('ERROR unexpected creation during zoom: ' + method);
        return create.apply(this, args);
      };
    }
  }
  let reads = 0, aborted = false, sceneRead = false, bufferRead = false;
  const fetchResource = window.fetch.bind(window);
  window.fetch = (url, options) => {
    const name = String(url);
    if (name.endsWith('.hdr')) {
      hdrRead = true;
      if (sceneRead) report('ERROR late environment read');
    }
    if (name.endsWith('.gltf')) {
      if (hdr && !hdrRead) report('ERROR missing environment read');
      if (!sky || sceneRead) report('ERROR unexpected scene read');
      sceneRead = true;
      if (material) return fetchResource(url, options).then(blendScene);
    }
    if (name.endsWith('.bin')) {
      if (!sceneRead || bufferRead) report('ERROR unexpected buffer read');
      bufferRead = true;
    }
    if (name.endsWith('.png')) {
      if (!bufferRead) report('ERROR texture requested before geometry');
      ++reads;
      if (missing && reads === 2) return Promise.resolve(new Response(null, {status: 404}));
    }
    if (!duringRead || !name.endsWith(stopAt)) return fetchResource(url, options);
    return new Promise((resolve, reject) => {
      options.signal.addEventListener('abort', () => {
        aborted = true;
        reject(options.signal.reason);
      });
      requested = true;
      queueMicrotask(exit);
    });
  };
  // 只记录级别编号，不持有 GPUTexture。头盔的每张图都请求完整 mip 链。
  const uploaded = new WeakMap();
  let complete = 0;
  const copy = GPUCommandEncoder.prototype.copyBufferToTexture;
  GPUCommandEncoder.prototype.copyBufferToTexture = function(source, target, size) {
    const result = copy.call(this, source, target, size);
    const texture = target.texture;
    if (images && !ready && texture.mipLevelCount > 1) {
      copying = true;
      const levels = uploaded.get(texture) ?? new Set();
      const count = 1 + Math.floor(Math.log2(Math.max(texture.width, texture.height)));
      const level = target.mipLevel ?? 0;
      if (levels.has(level) || count !== texture.mipLevelCount)
        report('ERROR invalid mip chain');
      levels.add(level);
      uploaded.set(texture, levels);
      if (levels.size === count) ++complete;
    }
    return result;
  };
  // 不用加载秒数判定性能。在完整画面之后观察浏览器是否重新驱动交互帧。
  let resumed = false;
  const raf = window.requestAnimationFrame.bind(window);
  window.requestAnimationFrame = callback => raf(time => {
    if (ready) resumed = true;
    callback(time);
  });
  // HDR 场景刻意推迟任务投递，直到宿主再次提交画面。阻塞等待将无法继续。
  let resumeJob;
  const send = Worker.prototype.postMessage;
  Worker.prototype.postMessage = function(...args) {
    const bytes = args[0]?.buffer;
    if (!(bytes instanceof ArrayBuffer)) return send.apply(this, args);
    const op = args[0].op;
    if (op !== 1) {
      jobs.push(op);
      if (location.search === '?hdr') {
        if (resumeJob) report('ERROR overlapping jobs');
        resumeJob = () => send.apply(this, args);
        return;
      }
      const result = send.apply(this, args);
      if (cancelOp === op && !requested) {
        requested = true;
        queueMicrotask(exit);
      }
      return result;
    }
    if (corrupt && images === 1) new Uint8Array(bytes).fill(0);
    const result = send.apply(this, args);
    ++images;
    if (duringDecode && !requested) {
      requested = true;
      exit();
    }
    return result;
  };
  let mipReports = 0;
  const print = Module.print;
  Module.printErr = text => {
    if (missing && reads === 2 && !skipped && text.includes('无法读取模型贴图'))
      skipped = true;
    else if (corrupt && images === 2 && !skipped && text.includes('无法解码模型贴图'))
      skipped = true;
    else report('ERROR ' + text);
  };
  Module.print = text => {
    print(text);
    if (text.includes('正在加载模型')) sky = true;
    if (/^mip-us [0-9]+$/.test(text)) ++mipReports;
    if (text.includes('拖动旋转')) {
      if (mipReports !== 1) report('ERROR unexpected mip reports ' + mipReports);
      if (jobs.join(',') !== '2,3,4') report('ERROR unexpected background jobs ' + jobs);
      ready = reads === 15 && images === reads - Number(missing) &&
              complete === images - Number(corrupt) && skipped === (corrupt || missing) &&
              sky && preview;
      if (material && !blended) report('ERROR missing UV1 blend pipeline');
      if (!ready) report('ERROR incomplete loading, images ' + images + ', chains ' + complete);
    }
    if (!text.includes('已关闭')) return;
    if (duringRead && (!aborted || images)) report('ERROR read not aborted before shutdown');
    else if (cancelProgress && (!requested || !released))
      report('ERROR shutdown before queue notification');
    else if (cancelProgress) report(cancelBatch ? 'DONE combined upload drained' : 'DONE pending queue drained');
    else if (cancel && requested) report('DONE cancelled and drained');
    else if (!cancel && ready && !resumed) report('ERROR animation frames did not resume');
    else if (input && samples.length === sampleCount) {
      const ordered = [...samples].sort((a, b) => a - b);
      const percentile = p => ordered[Math.ceil(samples.length * p) - 1];
      report('DONE ' + JSON.stringify({samples, phases, firstMs: samples[0],
        maxMs: ordered.at(-1), p50Ms: percentile(.5), p95Ms: percentile(.95)}));
    } else if (!cancel && ready && changed > 1000) report('DONE drained ' + brown + ' warm, ' + changed + ' changed');
    else report('ERROR unexpected shutdown');
  };
  if (early) {
    // SDL 已注册输入回调，主函数返回后、首轮定时迭代前请求退出。
    Module.postRun = () => {
      requested = true;
      exit();
    };
    const open = GPU.prototype.requestAdapter;
    GPU.prototype.requestAdapter = function(...args) {
      report('ERROR device requested after early cancellation');
      return open.apply(this, args);
    };
    return;
  }
  if (cancelOp || duringRead || duringDecode) return;
  if (duringUpload) {
    const submit = GPUQueue.prototype.submit;
    GPUQueue.prototype.submit = function(...args) {
      const result = submit.apply(this, args);
      if (copying && !requested) {
        requested = true;
        exit();
      }
      return result;
    };
    return;
  }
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

  if (cancelProgress) {
    // 同一编码器须写入场景和天空两份常量，以及场景和投影两份独立的实例流。
    let combined = false;
    if (cancelBatch) {
      const targets = new WeakMap();
      const instances = new WeakMap();
      const batches = new WeakSet();
      const copy = GPUCommandEncoder.prototype.copyBufferToBuffer;
      GPUCommandEncoder.prototype.copyBufferToBuffer = function(...args) {
        const destination = args[2];
        if (ready) {
          const track = map => {
            if (!map.has(this)) map.set(this, new Set());
            map.get(this).add(destination);
          };
          if (destination.usage & GPUBufferUsage.VERTEX) track(instances);
          if (destination.usage & GPUBufferUsage.UNIFORM) track(targets);
        }
        return copy.apply(this, args);
      };
      const finish = GPUCommandEncoder.prototype.finish;
      GPUCommandEncoder.prototype.finish = function(...args) {
        const commands = finish.apply(this, args);
        if (instances.get(this)?.size >= 2 && targets.get(this)?.size >= 2) batches.add(commands);
        return commands;
      };
      const submit = GPUQueue.prototype.submit;
      GPUQueue.prototype.submit = function(commands) {
        combined = !acquired && commands.some(command => batches.has(command));
        return submit.call(this, commands);
      };
    }
    // 保留选中提交的真实队列通知，跨刷新请求退出，随后才允许完成交付。
    const done = GPUQueue.prototype.onSubmittedWorkDone;
    GPUQueue.prototype.onSubmittedWorkDone = function(...args) {
      const pending = done.apply(this, args);
      if (!ready || requested || (cancelBatch && !combined)) return pending;
      requested = true;
      const gate = new Promise(resolve => raf(() => {
        exit();
        raf(resolve);
      }));
      return Promise.all([pending, gate]).then(() => { released = true; });
    };
  }
  // 只在取得画布纹理后的提交上比较像素，忽略同一帧的离屏提交。
  let acquired = false, injected = false, batchFrames = 0;
  const current = GPUCanvasContext.prototype.getCurrentTexture;
  GPUCanvasContext.prototype.getCurrentTexture = function(...args) {
    const texture = current.apply(this, args);
    acquired = true;
    return texture;
  };
  const read = document.createElement('canvas');
  read.width = 768;
  read.height = 512;
  const ctx = read.getContext('2d', {willReadFrequently: true});
  const submit = GPUQueue.prototype.submit;
  GPUQueue.prototype.submit = function(...args) {
    submit.apply(this, args);
    if (resumeJob) {
      const resume = resumeJob;
      resumeJob = undefined;
      resume();
    }
    if (!acquired) {
      if (input && injected) lastOffscreenAt = performance.now();
      return;
    }
    acquired = false;
    const submitted = input ? performance.now() : 0;
    queueMicrotask(() => {
      if (changed > 1000) return;
      const readStart = input ? performance.now() : 0;
      ctx.drawImage(canvas, 0, 0);
      const pixels = ctx.getImageData(260, 80, 388, 352).data;
      const readAt = input ? performance.now() : 0;
      let warm = 0, delta = 0;
      for (let i = 0; i < pixels.length; i += 4) {
        if (pixels[i] > pixels[i + 2] + 15) warm++;
        if (previous && Math.abs(pixels[i] - previous[i]) > 8) delta++;
      }
      if (!ready) {
        if (images > 0 && images < 15 && warm > 1000) preview = true;
        return;
      }
      if (cancelBatch && !requested) {
        if (++batchFrames >= 12) return report('ERROR no combined scene, sky and shadow upload');
        // 固定视角会命中阴影缓存。交替缩放以触发投影更新。
        canvas.dispatchEvent(new WheelEvent('wheel', {
          deltaY: batchFrames % 2 ? 120 : -120, clientX: 500, clientY: 250, bubbles: true
        }));
      }
      if (input && document.hidden) return report('ERROR input profiling requires a visible page');
      if (input && injected && warm < 1000) return report('ERROR missing model after input');
      if (cancelProgress || warm < 1000 || !resumed) return;
      if (!previous) {
        // 先观察一次完整静止帧。相机变化后的绘制仍可创建新的绑定组。
        if (!location.search) {
          if (++settled === 1) return;
          if (staticGroups) return report('ERROR recreated bind groups in static frame');
        }
        if (input && !drag && ++settled < 5) return;
        brown = warm;
        previous = pixels;
        if (drag) return raf(move);
        const zoom = () => {
          const event = new WheelEvent('wheel', {
            deltaY: input ? (samples.length % 2 ? 120 : -120) : -240,
            clientX: 500, clientY: 250, bubbles: true
          });
          injected = true;
          if (input) sentAt = performance.now();
          canvas.dispatchEvent(event);
          if (input) dispatched = performance.now();
        };
        // 默认场景在查看器同轮刷新回调之后注入，其他场景保留提交后立即注入。
        if (input || !location.search) raf(zoom);
        else zoom();
      } else if (injected && delta > 1000) {
        if (input) {
          // 读回只确认本次提交可见的模型变化，延迟截止到提交返回。
          samples.push(submitted - sentAt);
          phases.push({dispatchMs: dispatched - sentAt,
            lastOffscreenMs: lastOffscreenAt === undefined ? null : lastOffscreenAt - sentAt,
            readbackMs: readAt - readStart,
            intervalMs: lastInput === undefined ? null : sentAt - lastInput});
          lastInput = sentAt;
          lastOffscreenAt = undefined;
          if (samples.length < sampleCount) {
            injected = false;
            if (drag) {
              previous = pixels;
              return raf(move);
            }
            previous = undefined;
            settled = 0;
            return;
          }
          if (drag) orbitDrag.release();
        }
        changed = delta;
        exit();
      } else if (injected && (input || !location.search)) {
        report('ERROR input missed the next canvas submission at sample ' + (samples.length + 1));
      }
    });
  };
})();
