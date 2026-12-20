// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#version 450
layout(location = 0) out vec4 color;
layout(set = 0, binding = 0) uniform Color { vec4 tint; } constants;
layout(set = 0, binding = 1) uniform texture2D image;
layout(set = 0, binding = 2) uniform sampler filtering;
void main() {
  vec4 sample_color = texture(sampler2D(image, filtering), vec2(0.25, 0.75));
  color = mix(constants.tint, vec4(0, 1, 0, 1), sample_color.r);
}
