// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <cstdio>
#include <granit/integrations/imgui/renderer.h>

#define VERIFY(expr)                                                                               \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "imgui %d: %s\n", __LINE__, #expr);                                     \
      return 1;                                                                                    \
    }                                                                                              \
  } while (false)

int main() {
  using namespace granit::integration::imgui;
  renderer r({}, granit::gpu::texture_format::rgba8_unorm);
  ImDrawList list(nullptr);
  ImDrawData data;
  VERIFY(r.capture(data).error() == issue::invalid_data);
  data.Valid = true;
  data.DisplaySize = {16, 16};
  data.CmdLists.push_back(&list);
  ImDrawCmd cmd;
  cmd.ClipRect = {0, 0, 16, 16};
  cmd.ElemCount = 3;
  list.CmdBuffer.push_back(cmd);
  VERIFY(r.capture(data).error() == issue::invalid_data);
  list.IdxBuffer.resize(3, 0);
  list.VtxBuffer.resize(1, ImDrawVert{});
  auto& c = list.CmdBuffer[0];
  c.UserCallback = [](const ImDrawList*, const ImDrawCmd*) {};
  VERIFY(r.capture(data).error() == issue::unsupported_callback);
  VERIFY(r.capture(data, {}, c.UserCallback).ok());
  r.cancel();
  c.UserCallback = nullptr;
  c.IdxOffset = UINT32_MAX;
  VERIFY(r.capture(data).error() == issue::invalid_data);
  c.IdxOffset = 0;
  c.VtxOffset = UINT32_MAX;
  VERIFY(r.capture(data).error() == issue::invalid_data);
  c.VtxOffset = 0;
  list.IdxBuffer[1] = 1;
  VERIFY(r.capture(data).error() == issue::invalid_data);
  list.IdxBuffer[1] = 0;
  bool resolved = false;
  VERIFY(r.capture(data, [&](ImTextureID) {
            resolved = true;
            return std::optional<image_binding>{};
          }).error() == issue::missing_image);
  VERIFY(resolved);
  c.ClipRect.z = -1;
  VERIFY(r.capture(data).ok());
  VERIFY(r.capture(data).error() == issue::busy);
  VERIFY(r.detach(nullptr).error() == issue::busy);
  VERIFY(r.publish(nullptr).failed());
  VERIFY(r.take().failed());
  r.cancel();
  ImTextureData tex;
  tex.Create(ImTextureFormat_Alpha8, 1, 1);
  tex.Pixels[0] = 255;
  ImVector<ImTextureData*> textures;
  textures.push_back(&tex);
  data.Textures = &textures;
  c.TexRef = tex.GetTexRef();
  c.ClipRect.z = 16;
  VERIFY(r.capture(data).ok());
  r.cancel();
  VERIFY(tex.Status == ImTextureStatus_WantCreate && tex.TexID == ImTextureID_Invalid);
  textures.push_back(&tex);
  VERIFY(r.capture(data).error() == issue::invalid_data);
  VERIFY(r.detach(nullptr).ok());
  VERIFY(r.capture(data).error() == issue::stale);
}
