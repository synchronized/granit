// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "model.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <type_traits>

// 仅用于同次构建的宿主和计算模块。跨边界传值和局部图像编号，不传指针或容器布局。
namespace viewer::transfer {
inline void check(bool ok) {
  if (!ok)
    throw std::runtime_error("无效或过大的模型计算数据");
}
struct writer {
  std::span<std::byte> rest;
  void put(std::span<const std::byte> data) {
    check(data.size() <= rest.size());
    if (!data.empty())
      std::memcpy(rest.data(), data.data(), data.size());
    rest = rest.subspan(data.size());
  }
  template <class T> void value(const T& v) {
    static_assert(std::is_trivially_copyable_v<T>);
    put(std::as_bytes(std::span(&v, 1)));
  }
  template <class C> void sequence(const C& v) {
    check(v.size() <= UINT32_MAX);
    value(static_cast<std::uint32_t>(v.size()));
    put(std::as_bytes(std::span(v.data(), v.size())));
  }
  caors::vector<std::shared_ptr<image>> images{};
  void slot(texture_slot& s) {
    value(s.sampling);
    if (!s.source) {
      value(UINT32_MAX);
      return;
    }
    auto it = std::find(images.begin(), images.end(), s.source);
    value(static_cast<std::uint32_t>(it - images.begin()));
    if (it != images.end())
      return;
    images.push_back(s.source);
    sequence(s.source->path);
    sequence(s.source->encoded);
  }
};
struct reader {
  std::span<const std::byte> rest;
  auto take(std::size_t size) {
    check(size <= rest.size());
    auto bytes = rest.first(size);
    rest = rest.subspan(size);
    return bytes;
  }
  template <class T> void value(T& v) {
    static_assert(std::is_trivially_copyable_v<T>);
    std::memcpy(&v, take(sizeof(T)).data(), sizeof(T));
  }
  std::uint32_t count() {
    std::uint32_t n{};
    value(n);
    return n;
  }
  template <class T> auto block() {
    static_assert(std::is_trivially_copyable_v<T>);
    auto size = count();
    check(size <= rest.size() / sizeof(T));
    return take(size * sizeof(T));
  }
  template <class C> void sequence(C& v) {
    using T = typename C::value_type;
    auto bytes = block<T>();
    v.resize(bytes.size() / sizeof(T));
    if (!bytes.empty())
      std::memcpy(v.data(), bytes.data(), bytes.size());
  }
  caors::vector<std::shared_ptr<image>> images{};
  void slot(texture_slot& s) {
    value(s.sampling);
    auto index = count();
    if (index == UINT32_MAX)
      return;
    check(index <= images.size());
    if (index == images.size()) {
      auto& src = images.emplace_back(std::make_shared<image>());
      sequence(src->path);
      sequence(src->encoded);
    }
    s.source = images[index];
  }
};
template <class Stream> void fields(Stream& stream, part_data& p) {
  stream.value(p.world);
  stream.value(p.color);
  stream.value(p.metallic);
  stream.value(p.roughness);
  stream.value(p.emission);
  stream.value(p.normal_scale);
  stream.value(p.occlusion);
  stream.value(p.alpha);
  stream.value(p.sides);
  stream.value(p.cutoff);
  stream.value(p.uv);
  auto& m = p.textures;
  for (auto* s : {&m.base, &m.metal, &m.normal, &m.occlusion, &m.emission})
    stream.slot(*s);
}
} // namespace viewer::transfer
