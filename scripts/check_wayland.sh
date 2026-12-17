#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set -euo pipefail
cd "$(dirname "$0")/.."
# 独立的套接字和软件 Vulkan 驱动，避免连接到宿主桌面。
export XDG_RUNTIME_DIR
XDG_RUNTIME_DIR=$(mktemp -d "${RUNNER_TEMP:-/tmp}/granit-wayland.XXXXXXXX")
export WAYLAND_DISPLAY=granit-viewer SDL_VIDEO_DRIVER=wayland
unset DISPLAY
icds=(/usr/share/vulkan/icd.d/lvp_icd*.json)
test -f "${icds[0]}" || { echo "未找到 Lavapipe ICD" >&2; exit 1; }
export VK_DRIVER_FILES="${icds[0]}" VK_ICD_FILENAMES="${icds[0]}"
weston --backend=headless-backend.so --socket="$WAYLAND_DISPLAY" --idle-time=0 \
  >"$XDG_RUNTIME_DIR/weston.log" 2>&1 &
pid=$!
finish() {
  kill "$pid" 2>/dev/null || true
  wait "$pid" || true
  cat "$XDG_RUNTIME_DIR/weston.log"
}
trap finish EXIT
for attempt in {1..100}; do
  [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] && break
  kill -0 "$pid"
  sleep 0.1
done
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
vulkaninfo --summary
cmake -Dpreset=linux-clang-release -P scripts/check_desktop.cmake
