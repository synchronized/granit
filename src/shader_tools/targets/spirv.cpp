// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "target.h"
#include <caors/containers/vector.h>
#include <cstring>
#include <fstream>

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
  if (!in.hash.number(data.size()) || !in.hash.hash.update(raw).ok())
    return validation_failure(in, "SPIR-V 写入或摘要失败");
  caors::vector<std::uint32_t> key;
  if (in.cache) {
    key.assign(data.begin(), data.end());
    if (in.cache->spirv.contains(key))
      return data;
  }
  if (!write(path, raw) || !validate_spirv_file(in.tools, path))
    return validation_failure(in, "spirv-val 不可用或验证失败");
  if (in.cache)
    in.cache->spirv.insert(std::move(key));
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

build_result<portable_interface> optimize_spirv(entry_artifact::payload& code,
                                                const validation_tools& tools,
                                                const std::filesystem::path& dir,
                                                const caors::string& where) {
  auto fail = [&](const char* message) {
    return caors::unexpected{build_error{step::validate, {where, message}, {}}};
  };
  auto& original = std::get<caors::vector<std::uint32_t>>(code);
  auto source = dir / "input.spv";
  auto output = dir / "optimized.spv";
  if (!write(source, std::as_bytes(std::span(original))) || !validate_spirv_file(tools, source))
    return fail("优化前的 SPIR-V 验证失败");
  auto before = reflect_portable(original);
  if (before.failed())
    return fail("优化前的 SPIR-V 反射失败");
  // 不允许工具未写输出时误用上一阶段的文件。
  std::filesystem::remove(output);
  // -O 会移除没有影响最终颜色的采样，保留绑定装饰也无法保留入口反射。
  if (!run({tools.spirv_opt, "--target-env=vulkan1.1", "--preserve-bindings",
            "--eliminate-local-single-block", "--eliminate-local-single-store", "--ssa-rewrite",
            "--ccp", "--simplify-instructions", "--redundancy-elimination",
            "--combine-access-chains", "--simplify-instructions", "--eliminate-dead-const",
            "--compact-ids", source, "-o", output}))
    return fail("spirv-opt 不可用、优化失败或产物无效");
  auto size = std::filesystem::file_size(output);
  if (size < 20 || size % 4 || size > UINT32_MAX)
    return fail("优化产物长度无效");
  caors::vector<std::uint32_t> result(size / 4);
  std::ifstream file(output, std::ios::binary);
  if (!file.read(reinterpret_cast<char*>(result.data()), static_cast<std::streamsize>(size)))
    return fail("无法读取优化产物");
  original = std::move(result);
  return std::move(before).value();
}
const compiler_target spirv_target{
    shader_format::spirv, "SPIR-V", SLANG_SPIRV, "spirv_1_3", extract, validate, encode};
} // namespace granit::shader_tools::detail
