// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "target.h"
#include <caors/containers/vector.h>
#include <cstring>

namespace granit::shader_tools::detail {
bool validate_spirv_file(const validation_tools& tools, const std::filesystem::path& path) {
  return run({tools.spirv_val, "--target-env", "vulkan1.1", path});
}

namespace {
words_view words(gpu::shader_code code) {
  return {static_cast<const std::uint32_t*>(code.data()), static_cast<std::size_t>(code.count())};
}
bool extract(ISlangBlob& blob, entry_artifact::payload& out) {
  auto size = blob.getBufferSize();
  if (size < 20 || size % 4)
    return false;
  auto& data = out.emplace<caors::vector<std::uint32_t>>(size / 4);
  std::memcpy(data.data(), blob.getBufferPointer(), size);
  return data.front() == 0x07230203u;
}

build_result<words_view> validate(gpu::shader_code code, validation_input& in) {
  auto path = in.directory / (std::to_string(in.index) + ".spv");
  auto data = words(code);
  auto raw = std::as_bytes(data);
  if (!write(path, raw) || !in.hash.number(data.size()) || !in.hash.hash.update(raw).ok())
    return validation_failure(in, "SPIR-V 写入或摘要失败");
  if (!validate_spirv_file(in.tools, path))
    return validation_failure(in, "spirv-val 不可用或验证失败");
  return data;
}

bool encode(gpu::shader_code code, writer& out) {
  auto data = words(code);
  if (data.size() < 5 || data.front() != 0x07230203u || data.size() > UINT32_MAX / 4)
    return false;
  out.u32(static_cast<std::uint32_t>(data.size_bytes()));
  for (auto word : data)
    out.u32(word);
  return true;
}
}
const compiler_target spirv_target{
    shader_format::spirv, "SPIR-V", SLANG_SPIRV, "spirv_1_3", extract, validate, encode};
} // namespace granit::shader_tools::detail
