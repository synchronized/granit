// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#version 450
void main() {
  vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
  gl_Position = vec4(p * 0.8 - 0.8, 0.0, 1.0);
}
