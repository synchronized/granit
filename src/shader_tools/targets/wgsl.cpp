// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "target.h"
#include <caors/containers/string.h>
#include <fstream>

namespace granit::shader_tools::detail {
namespace {
std::string_view text(gpu::shader_code code) {
  return {static_cast<const char*>(code.data()), static_cast<std::size_t>(code.count())};
}
bool extract(ISlangBlob& blob, entry_artifact::payload& out) {
  if (!blob.getBufferSize())
    return false;
  out.emplace<caors::string>(static_cast<const char*>(blob.getBufferPointer()),
                             blob.getBufferSize());
  return true;
}

build_result<words_view> validate(gpu::shader_code code, validation_input& in) {
  auto source = in.directory / (std::to_string(in.index) + ".wgsl");
  auto path = in.directory / (std::to_string(in.index) + ".web.spv");
  auto data = text(code);
  if (!in.hash.text(data))
    return validation_failure(in, "WGSL 写入或摘要失败");
  if (in.cache) {
    auto it = in.cache->wgsl.find(data);
    if (it != in.cache->wgsl.end())
      return words_view{it->second};
  }
  if (!write(source, std::as_bytes(std::span(data))) ||
      !run({in.tools.tint, "-f", "spirv", "-o", path, source}))
    return validation_failure(in, "Tint 不可用或 WGSL 验证失败");
  if (!validate_spirv_file(in.tools, path))
    return validation_failure(in, "spirv-val 不可用或验证失败");
  auto size = std::filesystem::file_size(path);
  if (size < 20 || size % 4)
    return validation_failure(in, "无效回译模块");
  in.converted.resize(size / 4);
  std::ifstream file(path, std::ios::binary);
  if (!file.read(reinterpret_cast<char*>(in.converted.data()), static_cast<std::streamsize>(size)))
    return validation_failure(in, "无法读取回译模块");
  if (in.cache)
    in.cache->wgsl.emplace(caors::string(data), in.converted);
  return words_view{in.converted};
}

bool encode(gpu::shader_code code, writer& out) { return out.required_text(text(code)); }
}
const compiler_target wgsl_target{
    shader_format::wgsl, "WGSL", SLANG_WGSL, nullptr, extract, validate, encode};
} // namespace granit::shader_tools::detail
