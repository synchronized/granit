// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

namespace {
TEST_CASE("强制布局哈希碰撞仍逐字段、逐组判断等价性", "[pipeline]") {
  impl::pipeline_cache cache;
  constexpr std::uint64_t collision = 42;
  using K = binding_kind;
  using S = shader_stage;
  auto group = [](binding_layout field) {
    auto record = std::make_shared<impl::resource_record>();
    record->kind = request_stage::bind_group_layout;
    record->bindings = std::make_unique<impl::binding_data>();
    record->bindings->fields.push_back(field);
    record->native = std::make_unique<impl::native_resource>();
    return record;
  };
  auto pipeline = [](std::initializer_list<impl::retained> groups) {
    auto record = std::make_shared<impl::resource_record>();
    record->kind = request_stage::pipeline_layout;
    record->bindings = std::make_unique<impl::binding_data>();
    record->bindings->dependencies = groups;
    record->native = std::make_unique<impl::native_resource>();
    return record;
  };
  binding_layout base{0, K::uniform_buffer, S::vertex, 16};
  auto first = group(base);
  REQUIRE_FALSE(cache.reuse_or_track(collision, first));
  binding_layout variants[] = {{1, K::uniform_buffer, S::vertex, 16},
                               {0, K::read_only_storage, S::vertex, 16},
                               {0, K::uniform_buffer, S::fragment, 16},
                               {0, K::uniform_buffer, S::vertex, 32},
                               {0, K::uniform_buffer, S::vertex, 16, true}};
  for (auto field : variants) {
    auto changed = group(field);
    REQUIRE_FALSE(cache.reuse_or_track(collision, changed));
    auto copy = group(field);
    REQUIRE(cache.reuse_or_track(collision, copy));
    CHECK(copy == changed);
  }
  auto second = group(variants[0]);
  auto pair = pipeline({first, second});
  auto reversed = pipeline({second, first});
  auto single = pipeline({first});
  auto equal = pipeline({group(base), group(variants[0])});
  CHECK(impl::layout_hash(*pair) == impl::layout_hash(*equal));
  CHECK_FALSE(cache.reuse_or_track(collision, pair));
  CHECK_FALSE(cache.reuse_or_track(collision, reversed));
  CHECK_FALSE(cache.reuse_or_track(collision, single));
  CHECK(cache.reuse_or_track(collision, equal));
  CHECK(equal == pair);
  auto empty = group(base);
  empty->bindings->fields.clear();
  auto no_groups = pipeline({});
  CHECK_FALSE(cache.reuse_or_track(collision, empty));
  CHECK_FALSE(cache.reuse_or_track(collision, no_groups));
  auto graphics = [&](depth_state state) {
    auto g = pipeline({no_groups});
    g->kind = request_stage::graphics_pipeline;
    g->bindings->pipeline = std::make_unique<impl::pipeline_state>();
    g->bindings->pipeline->depth = state;
    return g;
  };
  auto color_only = graphics({});
  auto opaque = graphics({compare_mode::less, true});
  auto read_only = graphics({compare_mode::less, false});
  auto reverse = graphics({compare_mode::greater, true});
  auto same = graphics({compare_mode::less, true});
  auto alpha = graphics({compare_mode::less, false});
  auto premult = graphics({compare_mode::less, false});
  alpha->bindings->pipeline->blend = blend_mode::source_over;
  premult->bindings->pipeline->blend = blend_mode::premultiplied_over;
  for (auto* g : {&color_only, &opaque, &read_only, &reverse, &alpha, &premult})
    CHECK_FALSE(cache.reuse_or_track(collision, *g));
  REQUIRE(cache.reuse_or_track(collision, same));
  CHECK(same == opaque);
  // 跨越多轮清理，已释放的记录不应被缓存保活，存活的碰撞项仍能命中。
  for (unsigned i = 0; i < 160; ++i) {
    auto temporary = group({i, K::sampler, S::fragment});
    std::weak_ptr<impl::resource_record> weak = temporary;
    REQUIRE_FALSE(cache.reuse_or_track(impl::layout_hash(*temporary), temporary));
    temporary.reset();
    CHECK(weak.expired());
  }
  auto again = pipeline({first, second});
  REQUIRE(cache.reuse_or_track(collision, again));
  CHECK(again == pair);
}

TEST_CASE("计算 Storage 运行时数组要求独占绑定和完整元素", "[pipeline]") {
  shader_binding bindings[] = {{0, 0, binding_kind::storage_buffer, shader_stage::compute, 32}};
  shader_member fields[] = {{"data", 0, 0, 0, 16, 16, 16, 0}, {"extra", 0, 0, 16, 4, 4}};
  reflected_entry entries[] = {{"main", shader_stage::compute, bindings, fields}};
  CHECK(shader_reflection::create(entries).failed());
  entries[0].members = std::span(fields).first(1);
  CHECK(shader_reflection::create(entries).ok());
  fields[0].stride = 0;
  CHECK(shader_reflection::create(entries).failed());
  fields[0].stride = 16;
  bindings[0].min_size = 8;
  CHECK(shader_reflection::create(entries).failed());
  bindings[0].min_size = 16;
  bindings[0].kind = binding_kind::uniform_buffer;
  CHECK(shader_reflection::create(entries).failed());
}

TEST_CASE("离线反射与制品深复制输入，错误候选不影响当前版本", "[pipeline]") {
  using enum shader_stage;
  shader_library active;
  {
    std::string name = "scale", field = "dest", entry = "main";
    shader_binding bindings[] = {{0, 0, binding_kind::storage_buffer, compute, 16}};
    shader_member members[] = {{field, 0, 0, 0, 4, 4, 4, 4}};
    reflected_entry entries[] = {{entry, compute, bindings, members}, {"second", vertex}};
    auto reflection = shader_reflection::create(entries).value();
    // 复制真实制品后破坏输入，验证加载器不借用代码和名称。
    auto binary = portable::artifact("fixed", shader_format::spirv).code;
    auto* first = static_cast<const std::uint32_t*>(binary.data());
    std::vector<std::uint32_t> words(first, first + binary.count());
    std::string text = "@compute @workgroup_size(1) fn main() {}";
    shader_artifact artifacts[] = {
        {name, shader_code::from_native<shader_format::spirv>(words), reflection},
        {name, shader_code::from_native<shader_format::wgsl>(text), reflection}};
    active = shader_library::load(artifacts).value();
    REQUIRE(active.find(name) != nullptr);
    CHECK(active.find(name) == active.find(name, shader_format::spirv));
    CHECK(active.find("missing") == nullptr);
    auto reversed = std::to_array({artifacts[1], artifacts[0]});
    auto copy = shader_library::load(reversed).value();
    CHECK(copy.find(name) == copy.find(name, shader_format::spirv));
    CHECK(shader_library::load(std::span(reversed).first(1)).failed());
    CHECK(shader_library{}.find(name) == nullptr);
    artifacts[1].code = artifacts[0].code;
    CHECK(shader_library::load(artifacts).failed());
    artifacts[1].code = shader_code::from_native<shader_format::wgsl>({});
    CHECK(shader_library::load(artifacts).failed());
    words[0] = 0;
    text[0] = 'X';
    CHECK(shader_library::load(std::span(artifacts).first(1)).failed());
    members[0].count = UINT64_MAX;
    CHECK(shader_reflection::create(entries).failed());
    members[0].count = 4;
    members[0].stride = 2;
    CHECK(shader_reflection::create(entries).failed());
    members[0].stride = 4;
    members[0].alignment = 3;
    CHECK(shader_reflection::create(entries).failed());
    members[0].alignment = 4;
    members[0].binding = 1;
    CHECK(shader_reflection::create(entries).failed());
    members[0].binding = 0;
    entries[1] = entries[0];
    CHECK(shader_reflection::create(entries).failed());
    name[0] = field[0] = entry[0] = 'X';
    bindings[0].min_size = 8;
  }
  REQUIRE_FALSE(active.find("missing", shader_format::wgsl));
  auto* wgsl = active.find("scale", shader_format::wgsl);
  auto* spirv = active.find("scale", shader_format::spirv);
  CHECK_FALSE(wgsl);
  REQUIRE(spirv);
  CHECK(std::memcmp(spirv->code.data(),
                    portable::artifact("fixed", shader_format::spirv).code.data(),
                    spirv->code.count() * 4) == 0);
  auto saved = spirv->reflection;
  active = {};
  CHECK(saved.entries().size() == 2);
  CHECK_FALSE(saved.find("main", vertex));
  auto* info = saved.find("main", compute);
  REQUIRE(info);
  CHECK(info->members.front().name == "dest");
  CHECK(info->bindings.front().min_size == 16);
}

TEST_CASE("重复模块核对借用内容且不保活已退休版本", "[pipeline]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  const auto code = portable::program("sample")->vertex->code;
  REQUIRE(code.format() == shader_format::spirv);
  auto* input = static_cast<const std::uint32_t*>(code.data());
  caors::vector<std::uint32_t> words(input, input + code.count());
  const auto borrowed = shader_code::from_native<shader_format::spirv>(words);
  auto before = impl::module_creations;
  auto first = d.request_shader_module(borrowed);
  auto second = d.request_shader_module(code);
  REQUIRE(impl::module_creations == before + 1);
  CHECK_FALSE(second.try_take());
  // 同一地址和长度，修改末尾指令后不能命中旧模块，也不能影响已接纳请求。
  words.back() = 0;
  auto invalid = d.request_shader_module(borrowed).try_take();
  REQUIRE(invalid);
  REQUIRE(invalid->failed());
  CHECK(invalid->error().issue == request_issue::invalid_shader);
  root.poll();
  auto a = std::move(*first.try_take()).value();
  auto b = std::move(*second.try_take()).value();
  CHECK(a.ref() != b.ref());
  a.reset();
  b.reset();
  root.poll();
  auto again = d.request_shader_module(code);
  CHECK(impl::module_creations == before + 2);
  root.poll();
  REQUIRE(again.try_take()->ok());
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("同设备合并模块请求，跨设备隔离且候选失败可重试", "[pipeline]") {
  // 同一逻辑名称的两个片元制品，分别代表依赖更新前后的库快照。
  // 模拟设备固定接收 SPIR-V，不能按宿主平台选择 WGSL。
  auto load = [](std::string_view name) {
    auto artifact = portable::artifact(name, shader_format::spirv);
    artifact.name = "surface";
    return shader_library::load({&artifact, 1}).value();
  };
  auto active = load("mask_color");
  auto candidate = load("mask_shadow");
  auto lookup = [](const shader_library& lib) {
    auto* artifact = lib.find("surface", target_shader_format());
    REQUIRE(artifact);
    return artifact->code;
  };
  auto root = create_instance().value();
  auto first = open_ready(root);
  auto second = open_ready(root);
  auto count = impl::module_creations;
  auto code = lookup(active);
  auto abandoned = first.request_shader_module(code);
  auto* callback = impl::last_module;
  callback->pending = 1;
  abandoned.cancel();
  auto keep = first.request_shader_module(code);
  auto peer = second.request_shader_module(code);
  REQUIRE(impl::module_creations == count + 2);
  root.poll();
  CHECK_FALSE(keep.try_take());
  auto other = std::move(*peer.try_take()).value();
  CHECK_FALSE(first.contains(other.ref()));
  callback->pending = 0;
  root.poll();
  auto current = std::move(*keep.try_take()).value();
  auto replacement = lookup(candidate);
  auto failed = first.request_shader_module(replacement);
  impl::last_module->code = caors::errc::backend_failure;
  root.poll();
  REQUIRE(failed.try_take()->failed());
  auto hit = first.request_shader_module(lookup(active));
  auto peer_hit = second.request_shader_module(lookup(active));
  auto retry = first.request_shader_module(replacement);
  REQUIRE(impl::module_creations == count + 4);
  root.poll();
  auto alias = std::move(*hit.try_take()).value();
  REQUIRE(alias.ref() != current.ref());
  alias.reset();
  CHECK(first.contains(current.ref()));
  REQUIRE(peer_hit.try_take()->ok());
  auto updated = std::move(*retry.try_take()).value();
  CHECK(first.contains(updated.ref()));
  CHECK_FALSE(second.contains(updated.ref()));
  CHECK(second.contains(other.ref()));
  // 第一个设备已完成重试，第二个仍可独立创建同一份新代码。
  auto peer_update = second.request_shader_module(lookup(candidate));
  REQUIRE(impl::module_creations == count + 5);
  root.poll();
  REQUIRE(peer_update.try_take()->ok());
  CHECK(first.contains(current.ref()));
  CHECK(second.contains(other.ref()));
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("预热按项限额，普通请求和驻留命中共享同一次后端创建", "[pipeline]") {
  auto root = create_instance().value();
  auto opening = root.request_device({.warmup_capacity = 1});
  latest->ready = latest->quiet = true;
  root.poll();
  auto gpu = std::move(*opening.try_take()).value();
  auto layout_request = gpu.request_pipeline_layout({});
  auto module_request = gpu.request_shader_module(portable::program("fixed")->compute->code);
  root.poll();
  auto layout = std::move(*layout_request.try_take()).value();
  auto module = std::move(*module_request.try_take()).value();
  auto warm = [&] {
    return gpu.request_compute_pipeline(layout.ref(), {module.ref(), "main"}, pipeline_use::warmup);
  };
  auto count = impl::pipeline_creations;
  auto discarded = warm();
  auto* callback = impl::last_pipeline;
  callback->pending = 1;
  discarded.cancel();
  REQUIRE(discarded.try_take()->failed());
  root.poll();
  auto full = warm().try_take();
  REQUIRE(full);
  REQUIRE(full->failed());
  CHECK(full->error().issue == request_issue::warmup_full);
  auto normal = gpu.request_compute_pipeline(layout.ref(), {module.ref(), "main"});
  REQUIRE(impl::pipeline_creations == count + 1);
  callback->pending = 0;
  root.poll();
  auto owner = std::move(*normal.try_take()).value();
  auto hit = warm();
  root.poll();
  REQUIRE(warm().try_take()->error().issue == request_issue::warmup_full);
  auto resident = std::move(*hit.try_take()).value();
  owner.reset();
  auto again = warm();
  REQUIRE(impl::pipeline_creations == count + 1);
  root.poll();
  REQUIRE(again.try_take()->ok());
  resident.reset();
  auto failed = warm();
  REQUIRE(impl::pipeline_creations == count + 2);
  impl::last_pipeline->code = caors::errc::backend_failure;
  root.poll();
  REQUIRE(failed.try_take()->failed());
  auto retry = warm();
  REQUIRE(impl::pipeline_creations == count + 3);
  root.poll();
  REQUIRE(retry.try_take()->ok());
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("模块快照独立持有载荷，哈希碰撞时仍区分格式", "[pipeline]") {
  // 用完全相同的字节隔离存储行为，不提交给设备。
  std::array<std::uint32_t, 1> words{0x41414141u};
  std::string text = "AAAA";
  auto binary = impl::find_shader_ops(shader_format::spirv)
                    ->copy(shader_code::from_native<shader_format::spirv>(words))
                    .value();
  auto source = impl::find_shader_ops(shader_format::wgsl)
                    ->copy(shader_code::from_native<shader_format::wgsl>(text))
                    .value();
  words[0] = 0;
  text[0] = 'B';
  REQUIRE(source.hash == binary.hash);
  CHECK_FALSE(binary == source);
  REQUIRE(binary.view().format() == shader_format::spirv);
  REQUIRE(binary.view().count() == 1);
  CHECK(*static_cast<const std::uint32_t*>(binary.view().data()) == 0x41414141u);
  REQUIRE(source.view().format() == shader_format::wgsl);
  REQUIRE(source.view().count() == 4);
  CHECK(std::string_view(static_cast<const char*>(source.view().data()), 4) == "AAAA");
}

TEST_CASE("管线索引碰撞仍需比较模块原文与固定状态", "[pipeline]") {
  impl::pipeline_cache cache;
  auto layout = std::make_shared<impl::resource_record>();
  auto make = [&](std::string_view fixture) {
    auto module = std::make_shared<impl::resource_record>();
    module->source =
        std::make_unique<impl::module_source>(impl::find_shader_ops(target_shader_format())
                                                  ->copy(portable::artifact(fixture).code)
                                                  .value());
    module->source->hash = 7;
    auto p = std::make_shared<impl::resource_record>();
    p->kind = request_stage::compute_pipeline;
    p->native = std::make_unique<impl::native_resource>();
    p->bindings = std::make_unique<impl::binding_data>();
    p->bindings->pipeline = std::make_unique<impl::pipeline_state>();
    p->bindings->pipeline->entry = "main";
    p->bindings->dependencies = {layout, module};
    return p;
  };
  auto a = make("empty");
  auto b = make("fixed");
  auto changed = make("empty");
  changed->bindings->pipeline->entry = "other";
  auto same = make("empty");
  CHECK_FALSE(cache.reuse_or_track(42, a));
  CHECK_FALSE(cache.reuse_or_track(42, b));
  CHECK_FALSE(cache.reuse_or_track(42, changed));
  CHECK(cache.reuse_or_track(42, same));
  CHECK(a == same);
}

TEST_CASE("图形输入按组检查设备、失效身份与组数上限，失败后仍可录制", "[pipeline]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    auto resolve = [&](auto r) {
      root.poll();
      auto v = r.try_take();
      REQUIRE(v);
      REQUIRE(v->ok());
      return std::move(*v).value();
    };
    auto make = [&](device& owner) {
      auto layout = resolve(owner.request_bind_group_layout({}));
      return resolve(owner.request_bind_group(layout.ref(), {}));
    };
    auto a = make(d);
    auto b = make(d);
    auto other = make(peer);
    auto image = resolve(d.request_texture(
        {8, 8, 1, 1, texture_format::depth32_float, texture_usage::render_attachment}));
    auto z = resolve(d.request_texture_view(image.ref()));
    auto e = d.create_command_encoder().value();
    bind_group_ref inputs[]{a.ref(), other.ref()};
    CHECK(e.begin_depth_pass({z.ref()}, inputs).failed());
    inputs[1] = b.ref();
    b.reset();
    CHECK(e.begin_depth_pass({z.ref()}, inputs).failed());
    REQUIRE(d.pipeline_limits().max_bind_groups == 4);
    bind_group_ref many[]{a.ref(), a.ref(), a.ref(), a.ref(), a.ref()};
    CHECK(e.begin_depth_pass({z.ref()}, many).failed());
    REQUIRE(e.begin_depth_pass({z.ref()}, std::span<const bind_group_ref>(many, 4)).ok());
    a.reset();
    REQUIRE(e.end_pass().ok());
    REQUIRE(std::move(e).finish().ok());
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("图形特化按阶段、编号和值合并在途请求", "[pipeline]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto resolve = [&](auto request) {
      root.poll();
      auto result = request.try_take();
      REQUIRE(result);
      REQUIRE(result->ok());
      return std::move(*result).value();
    };
    auto layout = resolve(d.request_pipeline_layout({}));
    auto vs = resolve(d.request_shader_module(portable::program("sample")->vertex->code));
    auto fs = resolve(d.request_shader_module(portable::program("sample")->fragment->code));
    graphics_pipeline_desc desc{layout.ref(), {vs.ref(), "main"}, {fs.ref(), "main"}};
    pipeline_constant values[] = {{7, 4}, {0, -1}};
    desc.specialization.fragment = values;
    auto count = impl::pipeline_creations;
    auto first = d.request_graphics_pipeline(desc);
    auto* pending = impl::last_pipeline;
    pending->pending = 1;
    std::swap(values[0], values[1]);
    auto same = d.request_graphics_pipeline(desc);
    REQUIRE(impl::pipeline_creations == count + 1);
    values[1].value = 8;
    auto changed = d.request_graphics_pipeline(desc);
    REQUIRE(impl::pipeline_creations == count + 2);
    desc.specialization = {values, {}};
    auto vertex = d.request_graphics_pipeline(desc);
    REQUIRE(impl::pipeline_creations == count + 3);
    for (auto invalid : {0u, 65536u}) {
      values[1].id = invalid;
      auto rejected = d.request_graphics_pipeline(desc).try_take();
      REQUIRE(rejected);
      REQUIRE(rejected->failed());
    }
    CHECK(impl::pipeline_creations == count + 3);
    pending->pending = 0;
    auto a = resolve(std::move(first));
    auto b = resolve(std::move(same));
    auto c = resolve(std::move(changed));
    auto v = resolve(std::move(vertex));
    values[1] = {7, 4};
    desc.specialization = {{}, values};
    auto reused = resolve(d.request_graphics_pipeline(desc));
    CHECK(impl::pipeline_creations == count + 3);
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("顶点输入按真实范围验证布局、初始化、跨设备与退休", "[pipeline]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    auto resolve = [&](auto r) {
      root.poll();
      auto v = r.try_take();
      REQUIRE(v);
      REQUIRE(v->ok());
      return std::move(*v).value();
    };
    auto layout = resolve(d.request_pipeline_layout({}));
    auto vertex = resolve(d.request_shader_module(portable::program("sample")->vertex->code));
    auto fragment = resolve(d.request_shader_module(portable::program("sample")->fragment->code));
    vertex_stream_layout streams[] = {{12, false}, {16, true}};
    vertex_attribute attrs[] = {{0, 0, 0, vertex_format::float3}, {1, 1, 0, vertex_format::float4}};
    graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
    desc.vertices = {streams, attrs};
    auto count = impl::pipeline_creations;
    auto pipeline = resolve(d.request_graphics_pipeline(desc));
    std::swap(attrs[0], attrs[1]);
    auto same = resolve(d.request_graphics_pipeline(desc));
    REQUIRE(impl::pipeline_creations == count + 1);
    streams[1].per_instance = false;
    auto different = resolve(d.request_graphics_pipeline(desc));
    REQUIRE(impl::pipeline_creations == count + 2);
    auto reject = [&] {
      auto r = d.request_graphics_pipeline(desc);
      root.poll();
      REQUIRE(r.try_take()->failed());
    };
    desc.color = texture_format::none;
    reject();
    desc.depth = {compare_mode::less, true};
    desc.blend = blend_mode::source_over;
    reject();
    desc.blend = blend_mode::replace;
    auto depth_pipeline = resolve(d.request_graphics_pipeline(desc));
    desc.color = texture_format::rgba8_unorm;
    auto color_depth = resolve(d.request_graphics_pipeline(desc));
    CHECK(depth_pipeline.ref() != color_depth.ref());
    desc.depth = {};
    attrs[0].location = 0;
    reject();
    attrs[0].location = 1;
    attrs[0].offset = 4;
    reject();
    attrs[0].offset = 0;
    streams[1].stride = 2049;
    reject();
    auto image = resolve(d.request_texture({4, 4, 1, 1, {}, texture_usage::render_attachment}));
    auto target = resolve(d.request_texture_view(image.ref(), {}));
    auto usage = buffer_usage::copy_dst | buffer_usage::vertex | buffer_usage::index;
    auto data = resolve(d.request_buffer({76, usage}));
    auto foreign = resolve(peer.request_buffer({76, usage}));
    auto e = d.create_command_encoder().value();
    auto* pending = impl::latest_commands;
    REQUIRE(e.begin_render_pass(target.ref()).ok());
    vertex_source buffers[] = {{data.ref(), 0}, {data.ref(), 36}};
    geometry_input input{buffers, index_source{data.ref(), 68, index_format::uint16}, 3, 1, 3, 2};
    CHECK(e.draw(pipeline.ref(), 3).failed());
    buffers[0].buffer = foreign.ref();
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    buffers[0].buffer = data.ref();
    input.indices->offset = 69;
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.indices->offset = 68;
    input.instances = 3;
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.instances = 2;
    input.first = UINT32_MAX;
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.first = 1;
    input.clip = scissor_rect{0, 0, 0, 4};
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.clip = scissor_rect{3, 0, UINT32_MAX, 4};
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.clip = scissor_rect{1, 2, 3, 2};
    REQUIRE(e.draw_geometry(pipeline.ref(), input).ok());
    input.clip.reset();
    REQUIRE(e.draw_geometry(pipeline.ref(), input).ok());
    REQUIRE(e.end_pass().ok());
    auto command = std::move(e).finish().value();
    auto q = d.default_queue();
    CHECK(q.submit(command).issue == submit_issue::uninitialized_read);
    auto clear = [&](std::uint64_t offset, std::uint64_t size) {
      auto clear_encoder = d.create_command_encoder().value();
      REQUIRE(clear_encoder.clear_buffer(data.ref(), offset, size).ok());
      auto work = std::move(clear_encoder).finish().value();
      REQUIRE(q.submit(work).observer);
      impl::latest_commands->safe = true;
      root.poll();
    };
    clear(0, 68);
    CHECK(q.submit(command).issue == submit_issue::uninitialized_read);
    clear(68, 8);
    data.reset();
    pipeline.reset();
    REQUIRE(q.submit(command).observer);
    pending->safe = true;
    root.poll();
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("双视图共享图形创建，撤回等待与异格式延迟互不影响", "[pipeline]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto resolve = [&](auto request) {
    root.poll();
    auto result = request.try_take();
    REQUIRE(result);
    REQUIRE(result->ok());
    return std::move(*result).value();
  };
  auto layout = resolve(d.request_pipeline_layout({}));
  auto vertex = resolve(d.request_shader_module(portable::program("sample")->vertex->code));
  auto fragment = resolve(d.request_shader_module(portable::program("sample")->fragment->code));
  graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
  const auto count = impl::pipeline_creations;
  auto game = d.request_graphics_pipeline(desc);
  auto* shared = impl::last_pipeline;
  shared->pending = 1;
  auto debug = d.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 1);
  debug.cancel();
  // 单采样基线下，非法组合必须在查找共享对象之前拒绝。
  desc.samples = 4;
  auto rejected = d.request_graphics_pipeline(desc).try_take();
  REQUIRE(rejected);
  REQUIRE(rejected->failed());
  CHECK(rejected->error().reason.code() == caors::make_error_code(caors::errc::unsupported));
  CHECK(impl::pipeline_creations == count + 1);
  desc.samples = 1;
  desc.color = texture_format::bgra8_unorm;
  auto preview = d.request_graphics_pipeline(desc);
  auto* delayed = impl::last_pipeline;
  REQUIRE(delayed != shared);
  delayed->pending = 1;
  for (unsigned i = 0; i < 3; ++i) {
    root.poll();
    CHECK_FALSE(game.try_take());
    CHECK_FALSE(preview.try_take());
    CHECK(impl::pipeline_creations == count + 2);
  }
  shared->pending = 0;
  root.poll();
  auto ready = game.try_take();
  REQUIRE(ready);
  REQUIRE(ready->ok());
  CHECK_FALSE(preview.try_take());
  delayed->pending = 0;
  root.poll();
  auto other = preview.try_take();
  REQUIRE(other);
  REQUIRE(other->ok());
  CHECK(d.contains(ready->value().ref()));
  CHECK(impl::pipeline_creations == count + 2);
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("光栅状态参与管线身份，非法请求不进入缓存", "[pipeline]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto layout_request = gpu.request_pipeline_layout({});
  auto vertex_request = gpu.request_shader_module(portable::program("sample")->vertex->code);
  auto fragment_request = gpu.request_shader_module(portable::program("sample")->fragment->code);
  root.poll();
  auto layout = std::move(*layout_request.try_take()).value();
  auto vertex = std::move(*vertex_request.try_take()).value();
  auto fragment = std::move(*fragment_request.try_take()).value();
  graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
  const auto count = impl::pipeline_creations;
  auto invalid = [&](raster_state state, caors::errc reason) {
    desc.raster = state;
    auto result = gpu.request_graphics_pipeline(desc).try_take();
    REQUIRE((result && result->failed()));
    CHECK(result->error().reason.code() == caors::make_error_code(reason));
  };
  invalid({.cull = static_cast<cull_mode>(255)}, caors::errc::invalid_argument);
  invalid({.front = static_cast<front_face>(255)}, caors::errc::invalid_argument);
  invalid({.bias = {1}}, caors::errc::invalid_argument);
  desc.depth = {compare_mode::less, true};
  invalid({.bias = {0, std::numeric_limits<float>::infinity()}}, caors::errc::invalid_argument);
  invalid({.bias = {0, 0, std::numeric_limits<float>::quiet_NaN()}}, caors::errc::invalid_argument);
  invalid({.bias = {0, 0, 1}}, caors::errc::unsupported);
  REQUIRE(impl::pipeline_creations == count);
  desc.raster = {};
  auto original = gpu.request_graphics_pipeline(desc);
  desc.raster.bias.slope_scale = -0.0f;
  auto equivalent = gpu.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 1);
  desc.raster.cull = cull_mode::front;
  auto front = gpu.request_graphics_pipeline(desc);
  desc.raster.front = front_face::clockwise;
  auto reversed = gpu.request_graphics_pipeline(desc);
  desc.raster.bias.constant = -1;
  auto offset = gpu.request_graphics_pipeline(desc);
  desc.raster.bias.slope_scale = 1;
  auto slope = gpu.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 5);
  root.poll();
  for (auto* request : {&original, &equivalent, &front, &reversed, &offset, &slope}) {
    auto result = request->try_take();
    CHECK((result && result->ok()));
  }
}

TEST_CASE("管线按代码与入口合并，观察者独立取消、交付和重试", "[pipeline]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  auto layout_request = gpu.request_pipeline_layout({});
  auto other_layout = peer.request_pipeline_layout({});
  auto code = portable::program("fixed")->compute->code;
  auto module_request = gpu.request_shader_module(code);
  auto copy_request = gpu.request_shader_module(code);
  auto other_module = peer.request_shader_module(code);
  auto vertex_request = gpu.request_shader_module(portable::program("sample")->vertex->code);
  auto fragment_request = gpu.request_shader_module(portable::program("sample")->fragment->code);
  root.poll();
  auto take = [](auto& request) { return std::move(*request.try_take()).value(); };
  auto layout = take(layout_request);
  auto module = take(module_request);
  auto copy = take(copy_request);
  auto vertex = take(vertex_request);
  auto fragment = take(fragment_request);
  auto count = impl::pipeline_creations;
  auto request = [&](std::string_view name) {
    return gpu.request_compute_pipeline(layout.ref(), {module.ref(), name});
  };
  std::string name = "main";
  auto cancel = request(name);
  name[0] = 'X';
  auto* pending = impl::last_pipeline;
  pending->pending = 1;
  cancel.cancel();
  root.poll();
  auto first = request("main");
  auto second = gpu.request_compute_pipeline(layout.ref(), {copy.ref(), "main"});
  CHECK_FALSE(first.try_take());
  REQUIRE(impl::pipeline_creations == count + 1);
  auto foreign_layout = take(other_layout);
  auto foreign_module = take(other_module);
  auto foreign =
      peer.request_compute_pipeline(foreign_layout.ref(), {foreign_module.ref(), "main"});
  REQUIRE(impl::pipeline_creations == count + 2);
  pending->pending = 0;
  root.poll();
  auto a = take(first);
  auto b = take(second);
  CHECK(a.ref() != b.ref());
  a.reset();
  CHECK(gpu.contains(b.ref()));
  auto hit = request("main");
  REQUIRE(impl::pipeline_creations == count + 2);
  auto fail = request("missing");
  auto again = request("missing");
  REQUIRE(impl::pipeline_creations == count + 3);
  impl::last_pipeline->code = caors::errc::backend_failure;
  auto retry = request("missing");
  REQUIRE(impl::pipeline_creations == count + 4);
  root.poll();
  CHECK(hit.try_take()->ok());
  CHECK(foreign.try_take()->ok());
  CHECK(fail.try_take()->failed());
  CHECK(again.try_take()->failed());
  CHECK(retry.try_take()->ok());
  b.reset();
  auto recreated = request("main");
  REQUIRE(impl::pipeline_creations == count + 5);

  graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
  auto draw = gpu.request_graphics_pipeline(desc);
  auto shared = gpu.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 6);
  desc.fragment.name = "alternate";
  auto different = gpu.request_graphics_pipeline(desc);
  desc.fragment.module = vertex.ref();
  auto changed = gpu.request_graphics_pipeline(desc);
  desc.color = texture_format::bgra8_unorm;
  auto closing = gpu.request_graphics_pipeline(desc);
  auto waiting = gpu.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 9);
  auto* callback = impl::last_pipeline;
  callback->pending = 1;
  layout.reset();
  vertex.reset();
  fragment.reset();
  root.poll();
  CHECK(recreated.try_take()->ok());
  CHECK(draw.try_take()->ok());
  CHECK(shared.try_take()->ok());
  CHECK(different.try_take()->ok());
  CHECK(changed.try_take()->ok());
  root.request_close();
  root.poll();
  CHECK_FALSE(root.close_status().drained());
  CHECK(closing.try_take()->failed());
  CHECK(waiting.try_take()->failed());
  callback->pending = 0;
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("布局共享在途创建，取消只影响当前请求，失败或释放后可重新创建", "[pipeline]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  binding_layout fields[] = {{0, binding_kind::uniform_buffer, shader_stage::vertex, 16}};
  auto count = impl::binding_creations;
  auto cancelled = gpu.request_bind_group_layout(fields);
  auto* pending = impl::last_binding;
  pending->pending = 1;
  auto keep = gpu.request_bind_group_layout(fields);
  REQUIRE(impl::binding_creations == count + 1);
  cancelled.cancel();
  root.poll();
  CHECK_FALSE(keep.try_take());
  pending->pending = 0;
  root.poll();
  auto owner = std::move(*keep.try_take()).value();
  auto stale = owner.ref();
  owner.reset();
  CHECK_FALSE(gpu.contains(stale));
  auto failed = gpu.request_bind_group_layout(fields);
  REQUIRE(impl::binding_creations == count + 2);
  impl::last_binding->code = caors::errc::backend_failure;
  auto retry = gpu.request_bind_group_layout(fields);
  REQUIRE(impl::binding_creations == count + 3);
  root.poll();
  CHECK(failed.try_take()->failed());
  auto fresh = std::move(*retry.try_take()).value();
  CHECK(fresh.ref() != stale);
  CHECK(gpu.contains(fresh.ref()));
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("布局按完整内容复用，公开身份独立，组号按输入顺序验证", "[pipeline]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  using K = binding_kind;
  using S = shader_stage;
  binding_layout fields[] = {{4, K::sampler, S::fragment},
                             {1, K::uniform_buffer, S::vertex, 64, true}};
  auto count = impl::binding_creations;
  auto a = gpu.request_bind_group_layout(fields);
  std::swap(fields[0], fields[1]);
  auto b = gpu.request_bind_group_layout(fields);
  auto c = peer.request_bind_group_layout(fields);
  CHECK(impl::binding_creations == count + 2);
  fields[0].dynamic = false;
  auto changed = gpu.request_bind_group_layout(fields);
  CHECK(impl::binding_creations == count + 3);
  fields[0].visibility = {};
  CHECK(gpu.request_bind_group_layout(fields).try_take()->failed());
  fields[0] = {1, K::storage_buffer, S::vertex};
  CHECK(gpu.request_bind_group_layout(fields).try_take()->failed());
  fields[0] = {1, K::texture, S::fragment, 0, true};
  CHECK(gpu.request_bind_group_layout(fields).try_take()->failed());
  root.poll();
  auto first = std::move(*a.try_take()).value();
  auto second = std::move(*b.try_take()).value();
  auto foreign = std::move(*c.try_take()).value();
  auto plain = std::move(*changed.try_take()).value();
  resource_info aliases[2];
  REQUIRE(gpu.inspect(first.ref(), std::span(aliases).first(1)).value().written == 1);
  REQUIRE(gpu.inspect(second.ref(), std::span(aliases).last(1)).value().written == 1);
  CHECK(aliases[0].id == aliases[1].id);
  CHECK(aliases[0].public_ids == 2);
  CHECK(first.ref() != second.ref());
  first.reset();
  CHECK(gpu.contains(second.ref()));
  bind_group_layout_ref layouts[] = {second.ref(), plain.ref()};
  shader_binding req[] = {{0, 1, K::uniform_buffer, S::vertex, 64}};
  auto good = gpu.request_pipeline_layout(layouts, req);
  auto equivalent = gpu.request_pipeline_layout(layouts);
  CHECK(impl::binding_creations == count + 4);
  std::swap(layouts[0], layouts[1]);
  auto reversed = gpu.request_pipeline_layout(layouts);
  CHECK(impl::binding_creations == count + 5);
  std::swap(layouts[0], layouts[1]);
  req[0].min_size = 128;
  CHECK(gpu.request_pipeline_layout(layouts, req).try_take()->failed());
  req[0].min_size = 64;
  req[0].visibility = S::fragment;
  CHECK(gpu.request_pipeline_layout(layouts, req).try_take()->failed());
  layouts[1] = foreign.ref();
  CHECK(gpu.request_pipeline_layout(layouts).try_take()->failed());
  bind_group_layout_ref too_many[5]{};
  auto rejected = gpu.request_pipeline_layout(too_many).try_take();
  REQUIRE(rejected);
  CHECK(rejected->error().reason.code() == caors::make_error_code(caors::errc::unsupported));
  root.poll();
  auto layout = std::move(*good.try_take()).value();
  auto sibling = std::move(*equivalent.try_take()).value();
  CHECK(reversed.try_take()->ok());
  auto stale = layout.ref();
  CHECK(stale != sibling.ref());
  layout.reset();
  CHECK_FALSE(gpu.contains(stale));
  CHECK(gpu.contains(sibling.ref()));
  root.request_close();
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("绑定范围、用途和类型在取得保活时校验，绑定组独立持有视图", "[pipeline]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  binding_layout fields[] = {{0, binding_kind::uniform_buffer, shader_stage::vertex, 16},
                             {1, binding_kind::texture, shader_stage::fragment}};
  auto layout_request = gpu.request_bind_group_layout(fields);
  auto buffer_request_a = gpu.request_buffer({512, buffer_usage::uniform});
  auto buffer_request_b = gpu.request_buffer({512, buffer_usage::copy_src});
  auto other = peer.request_buffer({512, buffer_usage::uniform});
  texture_desc d{};
  d.width = d.height = 8;
  d.usage = texture_usage::sampled;
  auto image_request = gpu.request_texture(d);
  root.poll();
  auto image = std::move(*image_request.try_take()).value();
  auto pending = gpu.request_texture_view(image.ref());
  image.reset();
  root.poll();
  auto view = std::move(*pending.try_take()).value();
  auto layout = std::move(*layout_request.try_take()).value();
  auto uniform = std::move(*buffer_request_a.try_take()).value();
  auto wrong = std::move(*buffer_request_b.try_take()).value();
  auto foreign = std::move(*other.try_take()).value();
  auto fails = [&](binding entry) {
    binding entries[] = {entry, {1, view.ref()}};
    auto rejected = gpu.request_bind_group(layout.ref(), entries).try_take();
    REQUIRE(rejected);
    CHECK(rejected->failed());
  };
  fails({0, foreign.ref(), 0, 16});
  fails({0, wrong.ref(), 0, 16});
  fails({0, uniform.ref(), 1, 16});
  fails({0, uniform.ref(), 256, UINT64_MAX});
  fails({0, uniform.ref(), 0, 8});
  fails({0, view.ref()});
  fails({1, view.ref()});
  binding entries[] = {{1, view.ref()}, {0, uniform.ref(), 256, 256}};
  auto group_request = gpu.request_bind_group(layout.ref(), entries);
  view.reset();
  uniform.reset();
  layout.reset();
  root.poll();
  auto group = std::move(*group_request.try_take()).value();
  CHECK(impl::textures == 1);
  resource_info path[5]{};
  auto tree = gpu.inspect(group.ref(), path).value();
  REQUIRE(tree.written == 5);
  CHECK_FALSE(tree.truncated);
  CHECK(path[0].kind == request_stage::bind_group);
  CHECK(path[1].kind == request_stage::bind_group_layout);
  CHECK(path[2].kind == request_stage::buffer);
  CHECK(path[3].kind == request_stage::texture_view);
  CHECK(path[4].kind == request_stage::texture);
  for (std::size_t i = 1; i < 5; ++i) {
    CHECK(path[i].retained_by == (i == 4 ? 3u : 0u));
    CHECK(path[i].public_ids == 0);
  }
  group.reset();
  CHECK(impl::textures == 0);
  root.request_close();
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
}
}
