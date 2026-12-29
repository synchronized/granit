// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 两种测试共用往返轨迹，按住左键在面板外每 30 步折返。
const orbitDrag = (() => {
  let x = 500;
  function mouse(type, dx = 0) {
    x += dx;
    canvas.dispatchEvent(new PointerEvent(type, {
      pointerType: 'mouse', pointerId: 1, isPrimary: true,
      clientX: x, clientY: 250, button: dx ? -1 : 0, buttons: type === 'pointerup' ? 0 : 1,
      movementX: dx, bubbles: true
    }));
  }
  return {
    steps: 120,
    move(index) {
      if (!index) mouse('pointerdown');
      mouse('pointermove', Math.floor(index / 30) % 2 ? -4 : 4);
    },
    release() { mouse('pointerup'); }
  };
})();
