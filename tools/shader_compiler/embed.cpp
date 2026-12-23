// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <fstream>

namespace granit::cli {
void embed(std::span<const std::byte> bytes, const fs::path& header) {
  auto tmp = header;
  tmp += ".tmp";
  std::ofstream out(tmp, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << "#pragma once\n#include <granit/gpu/shader_library.h>\n"
         "namespace standard_shaders {\ninline constexpr unsigned char bytes[] = {\n";
  unsigned column = 0;
  for (auto b : bytes)
    out << std::to_integer<unsigned>(b) << "," << (++column % 20 ? ' ' : '\n');
  out << "\n};\ninline auto archive() noexcept { return std::as_bytes(std::span(bytes)); }\n}\n";
  out.close();
  fs::rename(tmp, header);
}
} // namespace granit::cli
