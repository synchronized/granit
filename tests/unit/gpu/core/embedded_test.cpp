// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <embedded_standard.h>
#include <embedded_test.h>
#include <granit/gpu/shader_library.h>

TEST_CASE("同一编译单元同时消费默认与自定义命名空间的着色器库", "[resource]") {
  using granit::gpu::shader_library;
  auto standard = shader_library::load_archive(standard_shaders::archive());
  auto custom = shader_library::load_archive(app::shaders::test::archive());
  REQUIRE(standard.ok());
  REQUIRE(custom.ok());
  CHECK(standard.value().find_program("standard", "mesh_unlit"));
  CHECK(custom.value().find_program("test", "empty"));
  CHECK_FALSE(custom.value().find_program("standard", "mesh_unlit"));
}
