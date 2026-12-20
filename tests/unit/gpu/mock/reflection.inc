// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

TEST_CASE("反射绑定预检复用实际设备的阶段与布局额度", "[pipeline]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    shader_binding vs[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::vertex, 16}};
    shader_binding fs[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 32}};
    reflected_entry pair[] = {{"vs", shader_stage::vertex, vs}, {"fs", shader_stage::fragment, fs}};
    CHECK(d.check_shader_bindings(pair).ok());
    impl::binding_limits caps;
    caps.total[0] = 1;
    CHECK(impl::check_shader_bindings(caps, pair) == caors::errc::success);
    fs[0].group = 1;
    CHECK(impl::check_shader_bindings(caps, pair) == caors::errc::unsupported);
    fs[0].group = 0;
    fs[0].kind = binding_kind::read_only_storage;
    CHECK(d.check_shader_bindings(pair).error().code() ==
          caors::make_error_code(caors::errc::invalid_argument));
    fs[0].kind = binding_kind::uniform_buffer;
    fs[0].min_size = d.binding_limits().max_uniform_binding_size + 1;
    CHECK(d.check_shader_bindings(pair).error().code() ==
          caors::make_error_code(caors::errc::unsupported));
    std::array<shader_binding, 13> many{};
    for (unsigned i = 0; i < many.size(); ++i)
      many[i] = {i % 4, i, binding_kind::uniform_buffer, shader_stage::fragment, 16};
    pair[1].bindings = std::span(many).first(12);
    CHECK(d.check_shader_bindings(pair).ok());
    pair[1].bindings = many;
    CHECK(d.check_shader_bindings(pair).error().code() ==
          caors::make_error_code(caors::errc::unsupported));
    shader_binding buffer[] = {{0, 0, binding_kind::storage_buffer, shader_stage::compute, 16}};
    reflected_entry cs[] = {{"cs", shader_stage::compute, buffer}};
    CHECK(d.check_shader_bindings(cs).ok());
    buffer[0].group = 1;
    CHECK(d.check_shader_bindings(cs).failed());
    CHECK(d.check_shader_bindings({}).failed());
    CHECK(d.check_shader_bindings(std::span(pair).first(1)).failed());
    d.request_close();
    CHECK(d.check_shader_bindings(cs).error().code() ==
          caors::make_error_code(caors::errc::cancelled));
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
