// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {mkdtempSync, readFileSync, readdirSync} from 'node:fs';
import {rm} from 'node:fs/promises';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {summarize, summarizeCpu, summarizeDrag, summarizePasses} from './interaction.mjs';

const [, , folder, chrome, ...args] = process.argv;
const windowed = args.includes('--windowed');
const modes = args.filter(arg => arg !== '--windowed');
const [mode] = modes;
const dragModes = ['--drag-profile', '--drag-late', '--drag-spaced'];
const supported = ['--timing', '--interaction', '--gpu-profile', '--cpu-profile',
                   '--input-profile', ...dragModes, '--drag-check'];
if (!folder || !chrome || modes.length > 1 || (mode && !supported.includes(mode)))
  throw Error('需要查看器输出目录和 Chrome 可执行路径，可加 --windowed 和一种采样模式 ' + supported.join('、'));

const timing = mode && mode !== '--input-profile' && mode !== '--drag-check';
const dragProfile = dragModes.includes(mode);
const readScript = path => readFileSync(new URL(path, import.meta.url), 'utf8');
const pointer = (dragProfile || mode === '--drag-check') ? readScript('./drag.js') : '';
const script = pointer + readScript(timing ? './timing.js' : './browser.js');
const files = new Map([['/index.html', 'text/html; charset=utf-8'],
  ['/granit_model_viewer.js', 'text/javascript'],
  ['/granit_model_viewer.wasm', 'application/wasm'],
  ['/sky.hdr', 'application/octet-stream']]);

const assets = 'assets/FlightHelmet/glTF';
for (const name of readdirSync(join(folder, assets))) {
  if (/^[a-zA-Z0-9_]+\.(png|gltf|bin)$/.test(name))
    files.set('/' + assets + '/' + name, name.endsWith('.png') ? 'image/png' : 'application/octet-stream');
}

async function run(query) {
  const profile = mkdtempSync(join(tmpdir(), 'granit-viewer-'));
  const server = createServer((request, response) => {
    const path = request.url.split('?')[0];
    if (/^\/viewer_decoder\.[a-f0-9]{64}\.js$/.test(path)) files.set(path, 'text/javascript');
    if (path === '/result' && request.method === 'POST') {
      let message = '';
      request.on('data', chunk => { message += chunk; });
      request.on('end', () => {
        response.end();
        server.emit('result', message);
      });
    } else if (path === '/sky.hdr' && query === '?hdr') {
      // 4×2 中性环境，不要求构建时提供本地 HDR。
      const header = Buffer.from('#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n');
      response.end(Buffer.concat([header, Buffer.alloc(32, Buffer.from([128, 128, 128, 128]))]));
    } else if (files.has(path)) {
      let body = readFileSync(join(folder, path.slice(1)));
      if (path === '/index.html') {
        body = body.toString().replace('<script src=', () => '<script>' + script + '</script><script src=');
      }
      response.writeHead(200, {'Content-Type': files.get(path)});
      response.end(body);
    } else {
      response.writeHead(404).end();
    }
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const url = 'http://127.0.0.1:' + server.address().port + '/index.html' + query;
  const flags = windowed ? ['--no-default-browser-check'] : ['--headless=new'];
  const browser = spawn(chrome, [...flags, '--no-first-run', '--enable-unsafe-webgpu',
    '--window-size=1000,780', '--user-data-dir=' + profile, url], {windowsHide: !windowed, stdio: 'ignore'});
  let timer;
  try {
    const result = await new Promise((resolve, reject) => {
      server.once('result', resolve);
      browser.once('error', reject);
      browser.once('exit', code => reject(Error('Chrome 提前退出 ' + code)));
      timer = setTimeout(() => reject(Error('等待查看器排空超时')), 90000);
    });
    if (!result.startsWith('DONE ')) throw Error(result);
    if (timing && mode !== '--timing') {
      const report = JSON.parse(result.slice(5));
      report.interaction = summarize(report.marks.events);
      if (dragProfile) report.drag = summarizeDrag(report.marks.events);
      if (mode === '--cpu-profile' || dragProfile)
        report.cpu = summarizeCpu(report.marks.cpuFrames);
      if (mode === '--gpu-profile') report.gpu = summarizePasses(report.marks.passes);
      console.log('DONE ' + JSON.stringify(report));
    } else console.log(result);
  } finally {
    clearTimeout(timer);
    server.close();
    if (browser.kill()) await once(browser, 'exit');
    // Windows 上浏览器退出后子进程仍可能短暂持有缓存文件，按文件占用错误重试。
    await rm(profile, {recursive: true, force: true, maxRetries: 12});
  }
}

if (!mode) {
  await run('?early');
  await run('?cancel');
  await run('?bake');
  await run('?inspect');
  await run('?mesh');
  await run('?cancel-hdr');
  await run('?hdr');
  await run('?scene');
  await run('?buffer');
  await run('?read');
  await run('?missing');
  await run('?decode');
  await run('?upload');
  await run('?cancel-progress');
  await run('?cancel-batch');
  await run('?corrupt');
  await run('?material');
}
await run(mode && mode !== '--timing' ? '?' + mode.slice(2) : '');
