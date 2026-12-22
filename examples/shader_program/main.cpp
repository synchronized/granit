// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/shader_tools/artifact.h>
#include <iostream>

int main(int argc, char** argv) {
  using namespace granit::shader_tools;
  using granit::gpu::shader_format;
  if (argc != 3) {
    std::cerr << "granit_shader_program <spirv-val> <tint>\n";
    return 1;
  }
  source_snapshot source{{},
                         [](std::string_view path) -> build_result<std::optional<caors::string>> {
                           if (path != "color.slang")
                             return std::optional<caors::string>{};
                           return std::optional<caors::string>{R"(
      [shader("vertex")] float4 vs(uint i : SV_VertexID) : SV_Position {
        return float4(float(i & 1) * 2 - 1, float(i >> 1) * 2 - 1, 0, 1);
      }
      [shader("fragment")] float4 fs() : SV_Target { return float4(1,0,0,1); }
    )"};
                         }};
  auto session = build_session::open(std::move(source), {argv[1], argv[2]});
  if (session.failed()) {
    std::cerr << session.error().detail.message << '\n';
    return 1;
  }
  std::string_view roots[] = {"color.slang"};
  target_profile targets[] = {{shader_format::spirv, "portable"},
                              {shader_format::wgsl, "portable"}};
  auto program = session.value().compile_program(roots, targets);
  if (program.failed()) {
    auto& detail = program.error().detail;
    std::cerr << detail.location << " " << detail.message << '\n';
    return 1;
  }
  for (const auto& output : program.value().targets) {
    for (const auto& entry : output.entries) {
      auto encoded = encode_stage(entry);
      if (encoded.failed()) {
        std::cerr << encoded.error().message << '\n';
        return 1;
      }
      std::cout << (output.profile.format == shader_format::spirv ? "SPIR-V " : "WGSL ")
                << entry.emitted_name << " " << encoded.value().size() << " bytes\n";
    }
  }
}
