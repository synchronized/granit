// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <ostream>

namespace granit::cli {
void embed(std::span<const std::byte> bytes, const fs::path& header) {
  write_output(header, [&](std::ostream& out) {
    out << "#pragma once\n#include <granit/gpu/shader_library.h>\n"
           "namespace standard_shaders {\ninline constexpr unsigned char bytes[] = {\n";
    unsigned column = 0;
    for (auto b : bytes)
      out << std::to_integer<unsigned>(b) << "," << (++column % 20 ? ' ' : '\n');
    out << "\n};\ninline auto archive() noexcept { return std::as_bytes(std::span(bytes)); }\n}\n";
  });
}
} // namespace granit::cli
