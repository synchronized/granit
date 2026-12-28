// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "decode_backend.h"
#include "model.h"
#include "transfer.h"
#include <filesystem>

namespace viewer {
namespace {
struct dependency {
  caors::string path;
  std::uint32_t size;
};
}
struct model_request::state {
  examples::io::reader& files;
  decode_backend& worker;
  std::filesystem::path folder;
  caors::byte_buffer packet;
  caors::vector<dependency> dependencies;
  std::size_t index{};
  std::size_t limit{};
  enum class phase { scene, inspect, buffer, mesh } step = phase::scene;
  state(examples::io::reader& reader, decode_backend& backend, const char* path)
      : files(reader), worker(backend), folder(std::filesystem::path(path).parent_path()) {
    files.read_all_async(path, file_limit);
  }
  void advance() {
    if (index < dependencies.size()) {
      auto path = folder / dependencies[index].path.c_str();
      files.read_all_async(path.string().c_str(), file_limit);
      step = phase::buffer;
    } else {
      worker.compute<viewer_decoder::mesh>(packet, limit);
      step = phase::mesh;
    }
  }
};

model_request::model_request(examples::io::reader& files, decode_backend& backend, const char* path)
    : impl(std::make_unique<state>(files, backend, path)) {}
model_request::~model_request() = default;
std::optional<caors::vector<part>> model_request::poll() {
  auto& s = *impl;
  using phase = state::phase;
  if (s.worker.starting())
    return {};
  if (s.step == phase::scene || s.step == phase::buffer) {
    auto result = s.files.try_take();
    if (!result)
      return {};
    if (!*result || (**result).empty())
      throw std::runtime_error("无法读取模型或外部缓冲");
    auto& bytes = **result;
    if (s.step == phase::scene) {
      auto size = static_cast<std::uint32_t>(bytes.size());
      s.packet.reserve(sizeof(size) + bytes.size());
      s.packet.append(std::as_bytes(std::span(&size, 1)));
      s.packet.append(bytes.view());
      s.worker.compute<viewer_decoder::inspect>(bytes);
      s.step = phase::inspect;
    } else {
      auto size = s.dependencies[s.index++].size;
      if (bytes.size() < size)
        throw std::runtime_error("glTF 外部缓冲长度不足");
      // 每段从四字节边界开始，保持 cgltf 访问器对齐。
      constexpr std::array<std::byte, 3> padding{};
      s.packet.append(std::span(padding).first((4 - s.packet.size() % 4) % 4));
      s.packet.append(bytes.view().first(size));
      s.advance();
    }
    return {};
  }
  auto result = s.worker.result();
  if (!result)
    return {};
  if (s.step == phase::inspect) {
    transfer::reader in{decode_backend::payload(*result)};
    s.limit = in.count();
    transfer::check(s.limit && s.limit <= viewer_decoder::mesh.max_output);
    auto total = s.packet.size();
    while (!in.rest.empty()) {
      auto& dep = s.dependencies.emplace_back();
      in.sequence(dep.path);
      in.value(dep.size);
      total = (total + 3) & ~std::size_t(3);
      transfer::check(dep.size <= viewer_decoder::mesh.max_input - total);
      total += dep.size;
    }
    s.packet.reserve(total);
    s.advance();
    return {};
  }
  // 先把结果移到稳定位置再借用，最后一个部件提交几何快照后归还计算预算。
  auto storage = std::make_shared<const caors::background::output>(std::move(*result));
  transfer::reader in{decode_backend::payload(*storage)};
  caors::vector<part> parts;
  auto count = in.count();
  transfer::check(count && count <= in.rest.size() / sizeof(part::world));
  for (std::uint32_t i = 0; i < count; ++i) {
    auto& p = parts.emplace_back();
    p.mesh = {storage, in.block<vertex>(), in.block<std::uint32_t>(),
              in.block<std::array<float, 2>>()};
    transfer::check(!p.mesh.vertices.empty() && !p.mesh.indices.empty() &&
                    p.mesh.index_count() % 3 == 0 &&
                    (p.mesh.uv1.empty() ||
                     p.mesh.uv1.size() == p.mesh.vertex_count() * sizeof(std::array<float, 2>)));
    transfer::fields(in, p);
  }
  transfer::check(in.rest.empty());
  for (auto& image : in.images)
    if (!image->path.empty())
      image->path = (s.folder / image->path.c_str()).string().c_str();
  return parts;
}
} // namespace viewer
