// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0,0)]] Texture2D<float4> source_image;
[[vk::binding(1,0)]] cbuffer Settings { float4 settings[1]; };

float4 fetch_pixel(int2 p) {
  return source_image.Load(int3(clamp(p, int2(0,0), int2(settings[0].xy)-1),0));
}

float2 signal_at(int2 p) {
  float4 c = fetch_pixel(p);
  return float2(sqrt(max(0.0, dot(c.rgb, float3(0.2126,0.7152,0.0722)))), c.a);
}
float4 main(float4 position : SV_Position) : SV_Target0 {
  int2 p = int2(position.xy);
  int2 dx = int2(1,0), dy = int2(0,1);
  float4 center = fetch_pixel(p);
  float2 m = signal_at(p), n = signal_at(p-dy), s = signal_at(p+dy);
  float2 w = signal_at(p-dx), e = signal_at(p+dx);
  float2 high = max(m,max(max(n,s),max(w,e)));
  float2 span = high - min(m,min(min(n,s),min(w,e)));
  // 透明黑轮廓无法由亮度识别，单独比较覆盖率。
  int k = span.y > span.x ? 1 : 0;
  if (span[k] < max(0.04, high[k]*0.125)) return center;

  float nw = signal_at(p-dx-dy)[k], ne = signal_at(p+dx-dy)[k];
  float sw = signal_at(p-dx+dy)[k], se = signal_at(p+dx+dy)[k];
  float h = 2*abs(n[k]+s[k]-2*m[k])+abs(nw+sw-2*w[k])+abs(ne+se-2*e[k]);
  float v = 2*abs(w[k]+e[k]-2*m[k])+abs(nw+ne-2*n[k])+abs(sw+se-2*s[k]);
  int2 normal = h>=v ? dy : dx;
  int2 tangent = h>=v ? dx : dy;
  float a = signal_at(p-normal)[k], b = signal_at(p+normal)[k];
  if (abs(a-m[k])>abs(b-m[k])) { normal = -normal; b = a; }
  float mid = (b+m[k])*0.5;
  float threshold = max(0.001, abs(b-m[k])*0.25);
  float2 distance_px = 9.0;
  float2 delta = 0;
  // 沿最强边缘双向查找端点，拒绝会把锯齿偏向错误一侧的位移。
  for (int side=0; side<2; ++side) {
    for (int i=1; i<=8; ++i) {
      int2 q = p + tangent*(side*2-1)*i;
      float d = (signal_at(q)[k]+signal_at(q+normal)[k])*0.5-mid;
      if (abs(d)>=threshold) { distance_px[side]=float(i); delta[side]=d; break; }
    }
  }
  int nearest = distance_px.x<distance_px.y ? 0 : 1;
  float edge = delta[nearest]*(m[k]-mid)<0 ?
    0.5-distance_px[nearest]/(distance_px.x+distance_px.y) : 0;
  float contrast = abs((n[k]+s[k]+w[k]+e[k])*0.25-m[k])/span[k];
  float subpixel = 0.5*smoothstep(0.125,0.75,contrast);
  return lerp(center, fetch_pixel(p+normal), max(edge,subpixel));
}
