// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 先接收消息，等独立 Wasm 实例就绪后再调用与桌面一致的 stb 解码器。
const initialized = new Promise(resolve => { Module['onRuntimeInitialized'] = resolve; });
self.onmessage = async event => {
  await initialized;
  const bytes = event.data;
  const input = _malloc(bytes.length + 12);
  let output = 0;
  try {
    if (!input) throw Error('allocation');
    HEAPU8.set(bytes, input + 12);
    output = _stbi_load_from_memory(input + 12, bytes.length, input, input + 4, input + 8, 4);
    if (!output) throw Error('decode');
    const width = HEAPU32[input >> 2], height = HEAPU32[(input >> 2) + 1];
    const rgba = HEAPU8.slice(output, output + width * height * 4);
    self.postMessage({width, height, bytes: rgba}, [rgba.buffer]);
  } catch {
    self.postMessage(null);
  } finally {
    _free(output);
    _free(input);
  }
};
