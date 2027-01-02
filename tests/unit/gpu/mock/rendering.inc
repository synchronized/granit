// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

template <class Request>
auto await_compound(Request request)
    -> decltype(caors_as_task(std::declval<caors::scope&>(), std::move(request))) {
  co_return co_await std::move(request);
}

TEST_CASE("同队列姿态在接纳后交付，上传和绘制独立退休", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  auto peer = open_ready(root);
  auto d = open_ready(root);
  {
    rd::palette_cache cache;
    caors::math::mat4_t<float> joint{1.f};
    rd::palette_matrices batch[]{{&joint, 1}};
    auto start = [&] {
      auto request = rd::palette_batch_request::begin(d, batch, &cache).value();
      CHECK(request.try_take_queued(peer)->failed());
      for (unsigned i = 0; i < 10; ++i) {
        root.poll();
        if (auto result = request.try_take_queued(d)) {
          CHECK(request.try_take(d)->failed());
          return std::move(*result);
        }
      }
      FAIL("未交付姿态");
    };
    SECTION("三个版本同时在途，旧快照及未完成上传均阻止复用") {
      auto first = start().value();
      auto a = impl::latest_commands;
      auto group = first.value.front().group();
      CHECK_FALSE(first.upload.status());
      first.value.clear();
      joint[3][0] = 2;
      auto second = start().value();
      auto b = impl::latest_commands;
      CHECK(second.value.front().group() != group);
      auto third = start().value();
      auto c = impl::latest_commands;
      CHECK(third.value.front().group() != second.value.front().group());
      CHECK(third.value.front().group() != group);
      REQUIRE(latest->submits == 3);
      b->safe = c->safe = true;
      root.poll();
      REQUIRE(third.upload.status());
      CHECK(third.upload.status()->ok());
      CHECK_FALSE(d.default_queue().reached(third.upload.point()).value());
      a->safe = true;
      root.poll();
      CHECK(d.default_queue().reached(third.upload.point()).value());
      auto next = start().value();
      CHECK(next.value.front().group() == group);
      impl::latest_commands->safe = true;
      root.poll();
      REQUIRE(next.upload.status());
      CHECK(next.upload.status()->ok());
    }
    SECTION("从等待完成切换为提前交付不重复提交") {
      latest->busy = true;
      auto request = rd::palette_batch_request::begin(d, batch).value();
      for (int i = 0; i < 10 && !latest->buffer_upload_bytes; ++i) {
        root.poll();
        REQUIRE_FALSE(request.try_take_queued(d));
      }
      REQUIRE(latest->buffer_upload_bytes == 48);
      REQUIRE(latest->submits == 0);
      latest->busy = false;
      root.poll();
      REQUIRE_FALSE(request.try_take(d));
      REQUIRE(latest->submits == 1);
      auto accepted = request.try_take_queued(d);
      REQUIRE(accepted);
      REQUIRE(accepted->ok());
      CHECK_FALSE(accepted->value().upload.status());
      CHECK(latest->submits == 1);
      CHECK(latest->buffer_upload_bytes == 48);
      impl::latest_commands->safe = true;
      root.poll();
    }
    SECTION("协程只在连续成功或失败缺口时恢复，取消独立解绑") {
      enum outcome { success, failure, loss };
      auto path = GENERATE(success, failure, loss);
      auto first = start().value();
      auto a = impl::latest_commands;
      auto later = start().value();
      auto b = impl::latest_commands;
      auto point = later.upload.point();
      caors::async_runtime runtime;
      caors::manual_executor render{8, 8};
      auto wait = [&](queue target) {
        return runtime.root_scope()
            .spawn(await_compound(target.wait_until(point)), caors::executor_ref{render})
            .value();
      };
      auto foreign = wait(peer.default_queue());
      auto one = wait(d.default_queue());
      auto cancelled = wait(d.default_queue());
      auto two = wait(d.default_queue());
      render.poll();
      REQUIRE(foreign.ready());
      CHECK(std::get<caors::error>(std::move(foreign).try_get().value().error()).code() ==
            peer.default_queue().reached(point).error().code());
      REQUIRE(cancelled.request_cancel());
      render.poll();
      REQUIRE(cancelled.ready());
      CHECK(
          std::get<caors::operation_failure>(std::move(cancelled).try_get().value().error()).code ==
          caors::operation_errc::cancelled);
      b->safe = true;
      root.poll();
      REQUIRE(later.upload.status());
      REQUIRE(later.upload.status()->ok());
      CHECK(render.poll() == 0);
      CHECK_FALSE(one.ready());
      CHECK_FALSE(two.ready());
      if (path == loss)
        a->lost = a->mapping = true;
      else if (path == failure)
        a->invalid = true;
      else
        a->safe = true;
      root.poll();
      auto expected = d.default_queue().reached(point);
      CHECK(expected.ok() == (path == success));
      auto immediate = wait(d.default_queue());
      render.poll();
      // 已登记的等待者在失败时取证。同轮排空后才登记的请求只能看到失效点。
      for (auto* task : {&one, &two}) {
        REQUIRE(task->ready());
        auto result = std::move(*task).try_get().value();
        REQUIRE(result.ok() == (path == success));
        if (!result)
          CHECK(std::get<caors::error>(result.error()).code() ==
                caors::make_error_code(caors::errc::backend_failure));
      }
      REQUIRE(immediate.ready());
      auto current = std::move(immediate).try_get().value();
      REQUIRE(current.ok() == expected.ok());
      if (!current)
        CHECK(std::get<caors::error>(current.error()).code() == expected.error().code());
      if (path == loss) {
        CHECK_FALSE(d.close_status().drained());
        a->mapping = false;
        a->safe = true;
        root.poll();
      }
      CHECK(runtime.drained());
      render.close();
    }
    SECTION("拒绝不发布版本") {
      latest->admission = impl::submission_evidence::rejected_consumed;
      CHECK(start().failed());
    }
    SECTION("上传失败使后续完成点失败，丢失后仍等待安全退休") {
      bool lost = GENERATE(false, true);
      auto first = start().value();
      auto a = impl::latest_commands;
      auto next = start().value();
      impl::latest_commands->safe = true;
      if (lost)
        a->mapping = a->lost = true;
      else
        a->invalid = true;
      root.poll();
      REQUIRE(first.upload.status());
      CHECK(first.upload.status()->failed());
      CHECK(d.default_queue().reached(next.upload.point()).failed());
      if (lost) {
        CHECK(d.close_status().device_lost());
        CHECK_FALSE(d.close_status().drained());
        a->mapping = false;
        a->safe = true;
        root.poll();
      }
    }
  }
  root.request_close();
  for (int i = 0; i < 12; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("几何上传校验输入、一次交付并按提交状态退休", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  auto peer = open_ready(root);
  bool injected_failure = false;
  auto opening = root.request_device({.submission_capacity = 1});
  latest->ready = latest->quiet = true;
  latest->max_buffer_size = 16384;
  root.poll();
  auto d = std::move(*opening.try_take()).value();
  {
    float values[9]{};
    auto bytes = std::as_bytes(std::span(values));
    rd::vertex_data streams[] = {{bytes, 12}, {bytes, 12}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                    {1, 1, 0, rd::vertex_format::float3}};
    std::uint16_t indices[] = {0, 1, 2};
    rd::geometry_upload_desc desc{
        3, streams, attrs,
        rd::index_data{std::as_bytes(std::span(indices)), rd::index_format::uint16}};
    auto start = [&] { return rd::geometry_upload_request::begin(d, desc); };
    SECTION("协程在接纳时交付资源，不等待上传终态") {
      caors::async_runtime runtime;
      caors::manual_executor render{4, 4};
      auto run = [&](auto request) {
        auto& owner = runtime.root_scope();
        auto task =
            owner
                .spawn(caors_as_queued_task(owner, std::move(request)), caors::executor_ref{render})
                .value();
        latest->busy = true;
        for (int i = 0; i < 8; ++i) {
          render.poll();
          root.poll();
        }
        REQUIRE_FALSE(task.ready());
        latest->busy = false;
        for (int i = 0; i < 8 && !task.ready(); ++i) {
          root.poll();
          render.poll();
        }
        REQUIRE(task.ready());
        auto result = std::move(task).try_get().value();
        REQUIRE(result.ok());
        CHECK_FALSE(result->upload.status());
        impl::latest_commands->safe = true;
        root.poll();
        REQUIRE(result->upload.status());
        CHECK(result->upload.status()->ok());
        return std::move(result->value);
      };
      caors::math::mat4_t<float> joint{1.f};
      rd::palette_matrices pose{&joint, 1};
      auto one = run(rd::palette_request::begin(d, pose).value());
      CHECK(d.contains(one.group()));
      auto batch = run(rd::palette_batch_request::begin(d, {&pose, 1}).value());
      REQUIRE(batch.size() == 1);
      CHECK(d.contains(batch.front().group()));
      auto geo = run(start().value());
      CHECK(rd::mesh::create(d, geo).ok());
      std::array<rd::animated_vertex, 3> frame{};
      for (auto& v : frame)
        v.normal = {0, 0, 1};
      auto animated = run(rd::vertex_animation_request::begin(d, geo, 1, frame).value());
      CHECK(animated.animation_frames() == 1);
      CHECK(animated.indices()->buffer.ref() == geo.indices()->buffer.ref());
      texture_desc image{1, 1, 1, 1, texture_format::rgba8_unorm, texture_usage::copy_dst};
      borrowed_texture_upload_source level{0, 0, {}, bytes.first(4)};
      auto tex = run(texture_upload_request::begin_borrowed(d, image, {&level, 1}).value());
      CHECK(d.contains(tex.ref()));
      auto mesh = rd::mesh::create(d, geo).value();
      auto baked = run(rd::vertex_animation_request::begin(d, mesh, 1, frame).value());
      CHECK(baked.primitives().front().source.animation_frames() == 1);
      CHECK(latest->submits == 6);
      CHECK(runtime.drained());
      render.close();
    }
    SECTION("预烘焙顶点版本按完整几何验证、换版和退休") {
      auto base = start().value();
      root.poll();
      REQUIRE_FALSE(base.try_take(d));
      impl::latest_commands->safe = true;
      root.poll();
      auto source = base.try_take(d)->value();
      std::array<rd::animated_vertex, 6> data{};
      for (auto& v : data) {
        v.normal = {0, 0, 2};
        v.tangent = {1, 0, 1, 1};
      }
      using upload = rd::vertex_animation_request;
      auto bake = [&] { return upload::begin(d, source, 2, data); };
      CHECK(upload::begin(peer, source, 2, data).failed());
      CHECK(upload::begin(d, source, 0, data).failed());
      CHECK(upload::begin(d, source, UINT32_MAX, data).failed());
      CHECK(upload::begin(d, source, 2, std::span(data).first(5)).failed());
      auto original = data.back();
      data.back().position[1] = std::numeric_limits<float>::infinity();
      CHECK(bake().failed());
      data.back() = original;
      data.back().normal = {};
      CHECK(bake().failed());
      data.back() = original;
      for (auto bad : {std::array<float, 4>{}, std::array<float, 4>{0, 0, 1, 1},
                       std::array<float, 4>{1, 0, 0, -1}}) {
        data.back().tangent = bad;
        CHECK(bake().failed());
      }
      data.back() = original;
      auto request = bake().value();
      CHECK(request.try_take_queued(peer)->failed());
      data.back().normal = {};
      SECTION("提交被拒绝时不交付") {
        latest->admission = impl::submission_evidence::rejected_consumed;
        for (int i = 0; i < 12; ++i) {
          root.poll();
          if (auto result = request.try_take_queued(d)) {
            CHECK(result->failed());
            CHECK(request.try_take(d)->failed());
            break;
          }
          REQUIRE(i != 11);
        }
      }
      SECTION("完成前提前交付并传递异步失败") {
        bool lost = GENERATE(false, true);
        injected_failure = true;
        for (int i = 0; i < 12; ++i) {
          root.poll();
          if (auto result = request.try_take_queued(d)) {
            REQUIRE(result->ok());
            auto& queued = result->value();
            CHECK(queued.value.animation_frames() == 2);
            CHECK_FALSE(queued.upload.status());
            auto* commands = impl::latest_commands;
            if (lost)
              commands->mapping = commands->lost = true;
            else
              commands->invalid = true;
            root.poll();
            REQUIRE(queued.upload.status());
            CHECK(queued.upload.status()->failed());
            CHECK(d.default_queue().reached(queued.upload.point()).failed());
            if (lost) {
              CHECK(d.close_status().device_lost());
              commands->mapping = false;
              commands->safe = true;
              root.poll();
            }
            break;
          }
          REQUIRE(i != 11);
        }
      }
      SECTION("等待完成后交付并保留跨级旧快照") {
        auto finish = [&](auto& job) {
          auto before = latest->submits;
          for (int i = 0; i < 12 && latest->submits == before; ++i) {
            root.poll();
            REQUIRE_FALSE(job.try_take(d));
          }
          REQUIRE(latest->submits == before + 1);
          impl::latest_commands->safe = true;
          root.poll();
          return job.try_take(d)->value();
        };
        auto animated = finish(request);
        CHECK(request.try_take_queued(d)->failed());
        CHECK(animated.animation_frames() == 2);
        CHECK(source.animation_frames() == 0);
        CHECK_FALSE(animated.valid_for(peer));
        data.back() = original;
        CHECK(upload::begin(d, animated, 2, data).failed());
        auto view = animated.select_attributes(d, source.attributes()).value();
        CHECK(view.animation_frames() == 2);
        rd::object obj;
        auto schema =
            rd::standard_surface::create(portable::standard(), rd::forward_inputs::basic).value();
        rd::material_instance surface(schema);
        rd::standard_surface::apply_full(surface, {}, {}).value();
        auto candidate = surface.prepare(d).value();
        auto before = latest->submits;
        for (unsigned i = 0; !candidate.poll(d).value(); ++i) {
          REQUIRE(i < 24);
          if (before != latest->submits) {
            impl::latest_commands->safe = true;
            before = latest->submits;
          }
          root.poll();
        }
        surface.publish(d, std::move(candidate)).value();
        obj.materials = {surface.current(d).value()};
        obj.levels = {{0, rd::mesh::create(d, source).value()},
                      {10, rd::mesh::create(d, view).value()}};
        auto snap = [&] { return rd::snapshot::create(std::span{&obj, 1u}); };
        CHECK(snap().failed());
        for (float weight : {-1.f, 1.1f, std::numeric_limits<float>::quiet_NaN()}) {
          obj.animation = rd::vertex_sample{0, 1, weight};
          CHECK(snap().failed());
        }
        obj.animation = rd::vertex_sample{0, 2, 0};
        CHECK(snap().failed());
        obj.animation = rd::vertex_sample{1, 0, .5f};
        auto previous = snap().value();
        auto next = bake().value();
        auto replacement = finish(next);
        CHECK(replacement != animated);
        obj.animation = rd::vertex_sample{0, 1, 1};
        obj.levels.back().resident = rd::mesh::create(d, replacement).value();
        CHECK(snap().ok());
        auto& old = previous.objects().front().value;
        REQUIRE(old.animation);
        CHECK(old.animation->first == 1);
        CHECK(old.levels.back().resident->primitives().front().source == view);
        // 同一对象可由不同视图选择骨骼、缺级回退或顶点动画，绘制包只保留实际采样。
        rd::skin_vertex joints[3]{};
        for (auto& joint : joints)
          joint.weights[0] = 1;
        desc.skin = joints;
        auto bone_request = start().value();
        auto bone = finish(bone_request);
        auto fields = bone.attributes();
        REQUIRE(fields.size() == 4);
        CHECK(bone.select_attributes(d, fields.first(2)).failed());
        auto empty = bone.select_attributes(d, fields.last(2)).value();
        CHECK(upload::begin(d, empty, 2, data).failed());
        auto single = upload::begin(d, bone, 2, data).value();
        auto converted = finish(single);
        CHECK(converted.required_joints() == 0);
        CHECK(converted.animation_frames() == 2);
        CHECK(std::ranges::equal(converted.attributes(), fields.first(2)));
        CHECK(converted.streams().size() == 2);
        auto subset =
            bone.select_attributes(d, std::array{fields[3], fields[1], fields[2]}).value();
        rd::primitive parts[] = {
            {bone, 1, 2, 1}, {subset, 0, 3, 0}, {bone, 0, 1, 2}, {subset, 1, 1, 1}};
        auto mesh = rd::mesh::create(d, parts, 4).value();
        CHECK(upload::begin(d, rd::mesh{}, 2, data).failed());
        CHECK(upload::begin(peer, mesh, 2, data).failed());
        parts[1].source = source;
        CHECK(upload::begin(d, rd::mesh::create(d, parts, 4).value(), 2, data).failed());
        auto multi = upload::begin(d, mesh, 2, data).value();
        CHECK(multi.try_take_queued(peer)->failed());
        auto baked = finish(multi);
        CHECK(multi.try_take_queued(d)->failed());
        CHECK(upload::begin(d, baked, 2, data).failed());
        CHECK(baked.material_slots() == 4);
        auto result = baked.primitives();
        REQUIRE(result.size() == 4);
        CHECK(result[0].source == result[2].source);
        CHECK(result[1].source == result[3].source);
        for (std::size_t i = 0; i < result.size(); ++i) {
          CHECK(result[i].first == parts[i].first);
          CHECK(result[i].count == parts[i].count);
          CHECK(result[i].material_slot == parts[i].material_slot);
          CHECK(result[i].source.animation_frames() == 2);
          CHECK(result[i].source.required_joints() == 0);
          CHECK(result[i].source.indices()->buffer.ref() == bone.indices()->buffer.ref());
          CHECK(mesh.primitives()[i].source.required_joints() == 1);
        }
        auto& reduced = result[1].source;
        REQUIRE(reduced.attributes().size() == 1);
        CHECK(reduced.attributes()[0].location == 1);
        CHECK(reduced.attributes()[0].stream == 0);
        REQUIRE(reduced.streams().size() == 1);
        CHECK(reduced.streams()[0].offset == bone.streams()[1].offset);
        CHECK(reduced.streams()[0].buffer.ref() == bone.streams()[1].buffer.ref());
        obj.levels = {{0, rd::mesh::create(d, bone).value()},
                      {5, {}},
                      {10, rd::mesh::create(d, view).value()}};
        CHECK(snap().failed());
        caors::math::mat4_t<float> identity{1.f};
        auto pose_request = rd::palette_request::begin(d, {&identity, 1}).value();
        obj.pose = finish(pose_request);
        auto mixed = snap().value();
        caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                     {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
        for (float eye : {1.f, 6.f, 11.f}) {
          rd::visibility camera;
          REQUIRE(camera.consume(mixed, clip, {0, 0, eye}).ok());
          auto list = rd::draw_list::collect(d, camera).value();
          REQUIRE(list.packets().size() == 1);
          const auto& packet = list.packets().front();
          CHECK(camera.demands().size() == (eye == 6 ? 1u : 0u));
          if (eye == 1) {
            CHECK(packet.pose == obj.pose);
            CHECK_FALSE(packet.animation);
          } else {
            CHECK(packet.pose.size() == 0);
            REQUIRE(packet.animation);
            CHECK(packet.animation->first == 1);
            CHECK(packet.animation->target == 1);
            CHECK(packet.animation->weight == 0);
          }
        }
      }
    }
    SECTION("蒙皮输入在设备请求前校验") {
      rd::skin_vertex skin[3]{};
      for (auto& vertex : skin)
        vertex = {{0, 1, 0, 0}, {.5f, .5f, 0, 0}};
      desc.skin = std::span(skin).first(2);
      CHECK(start().failed());
      desc.skin = skin;
      skin[2].joints[3] = 256;
      CHECK(start().failed());
      skin[2].joints[3] = 1;
      for (float w : {-1.f, .4f, std::numeric_limits<float>::quiet_NaN()}) {
        skin[1].weights[0] = w;
        CHECK(start().failed());
      }
      skin[1].weights[0] = .5f;
      attrs[1].location = 5;
      CHECK(start().failed());
      attrs[1].location = 1;
      auto upload = start().value();
      root.poll();
      REQUIRE_FALSE(upload.try_take(d));
      impl::latest_commands->safe = true;
      root.poll();
      auto geo = upload.try_take(d);
      REQUIRE(geo);
      REQUIRE(geo->ok());
      CHECK(geo->value().required_joints() == 2);
      CHECK(geo->value().streams().back().stride == 32);
      CHECK(geo->value().indices()->offset == 168);
      auto& full = geo->value();
      auto fields = full.attributes();
      REQUIRE(fields.size() == 4);
      CHECK(full.select_attributes(d, fields).value() == full);
      CHECK(full.select_attributes(peer, fields).failed());
      CHECK(full.select_attributes(d, {}).failed());
      CHECK(full.select_attributes(d, fields.first(2)).failed());
      CHECK(full.select_attributes(d, fields.first(3)).failed());
      rd::vertex_attribute subset[]{fields[0], fields[2], fields[3]};
      auto forged = fields[2];
      forged.offset = 4;
      CHECK(full.select_attributes(d, std::array{fields[0], forged, fields[3]}).failed());
      CHECK(full.select_attributes(d, std::array{fields[2], fields[2], fields[3]}).failed());
      auto view = full.select_attributes(d, subset).value();
      CHECK(full.attributes()[2].stream == 2);
      CHECK(view.streams().size() == 2);
      CHECK(view.streams().back().offset == full.streams().back().offset);
      CHECK(view.streams().back().buffer.ref() == full.streams().back().buffer.ref());
      geo.reset();
      CHECK(view.valid_for(d));
      CHECK(view.vertex_count() == 3);
      CHECK(view.required_joints() == 2);
      CHECK(view.attributes()[1].stream == 1);
      CHECK(view.attributes()[2].stream == 1);
      REQUIRE(view.indices());
      CHECK(view.indices()->offset == 168);
      CHECK(view.indices()->count == 3);
      CHECK(latest->submits == 1);
    }
    SECTION("姿态矩阵必须仿射且有限，错误设备不消费请求") {
      using matrix = caors::math::mat4_t<float>;
      matrix joints[]{matrix{1.f}, matrix{1.f}};
      CHECK(rd::palette_request::begin(d, {}).failed());
      joints[1][0][3] = 1;
      CHECK(rd::palette_request::begin(d, joints).failed());
      joints[1][0][3] = 0;
      joints[1][3][0] = std::numeric_limits<float>::infinity();
      CHECK(rd::palette_request::begin(d, joints).failed());
      joints[1][3][0] = 1;
      joints[1][3][3] = 0;
      CHECK(rd::palette_request::begin(d, joints).failed());
      joints[1][3][3] = 1;
      joints[1][2][1] = std::numeric_limits<float>::quiet_NaN();
      CHECK(rd::palette_request::begin(d, joints).failed());
      joints[1][2][1] = 0;
      std::array<matrix, 11> large;
      large.fill(matrix{1.f});
      auto rejected = rd::palette_request::begin(peer, large);
      REQUIRE(rejected.failed());
      REQUIRE(rejected.error().code() == caors::make_error_code(caors::errc::unsupported));
      auto request = rd::palette_request::begin(d, joints).value();
      REQUIRE(request.try_take(peer)->failed());
      for (unsigned i = 0; i < 10 && !latest->submits; ++i) {
        root.poll();
        REQUIRE_FALSE(request.try_take(d));
      }
      REQUIRE(latest->submits == 1);
      impl::latest_commands->safe = true;
      root.poll();
      auto ready = request.try_take(d);
      REQUIRE(ready);
      REQUIRE(ready->ok());
      CHECK(ready->value().size() == 2);
      CHECK(latest->buffer_upload_bytes == 96);
      CHECK(d.contains(ready->value().group()));
      CHECK_FALSE(peer.contains(ready->value().group()));
      CHECK(request.try_take(d)->failed());
    }
    SECTION("批量姿态共享布局并按实际矩阵数上传，旧版本保活") {
      using matrix = caors::math::mat4_t<float>;
      std::array<matrix, 41> joints;
      joints.fill(matrix{1.f});
      for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 3; ++r)
          joints[0][c][r] = static_cast<float>(3 * c + r + 1);
      rd::palette_matrices poses[]{joints, joints};
      CHECK(rd::palette_batch_request::begin(d, {}).failed());
      poses[1] = {};
      CHECK(rd::palette_batch_request::begin(d, poses).failed());
      poses[1] = joints;
      auto request = rd::palette_batch_request::begin(d, poses).value();
      joints[0][0][0] = 7;
      REQUIRE(request.try_take(peer)->failed());
      for (unsigned i = 0; i < 10 && !latest->submits; ++i) {
        root.poll();
        REQUIRE_FALSE(request.try_take(d));
      }
      REQUIRE(latest->submits == 1);
      auto& commands = *impl::latest_commands;
      REQUIRE(commands.uses.size() == 1);
      CHECK(commands.uses[0].offset == 0);
      CHECK(commands.uses[0].size == 3936);
      CHECK(latest->buffer_upload_bytes == 3936);
      std::array<float, 24> saved{};
      std::memcpy(saved.data(), commands.upload_prefix.data(), sizeof(saved));
      const std::array<float, 24> expected{
          1, 2, 3, 10, 4, 5, 6, 11, 7, 8, 9, 12, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
      };
      CHECK(saved == expected);
      REQUIRE_FALSE(request.try_take(d));
      CHECK(latest->buffer_upload_bytes == 3936);
      commands.safe = true;
      root.poll();
      auto ready = request.try_take(d);
      REQUIRE(ready);
      REQUIRE(ready->ok());
      auto& versions = ready->value();
      REQUIRE(versions.size() == 2);
      CHECK(versions[0].layout() == versions[1].layout());
      CHECK(versions[0].group() == versions[1].group());
      CHECK(versions[0] != versions[1]);
      CHECK(versions[0].first_joint() == 0);
      CHECK(versions[1].first_joint() == 41);
      const auto& a = versions[0];
      const auto& b = versions[1];
      CHECK(a.interpolate(b, 0).value() == a);
      CHECK(a.interpolate(b, 1).value() == b);
      CHECK(a.interpolate(a, .5f).value() == a);
      CHECK(a.interpolate({}, 0).failed());
      CHECK(rd::joint_palette{}.interpolate(b, 1).failed());
      for (float t : {-1.f, 1.1f, std::numeric_limits<float>::infinity(),
                      std::numeric_limits<float>::quiet_NaN()})
        CHECK(a.interpolate(b, t).failed());
      auto mixed = b.interpolate(a, .25f).value();
      CHECK(mixed.first_joint() == 41);
      CHECK(mixed.target_joint() == 0);
      CHECK(mixed.weight() == .25f);
      CHECK(mixed == b.interpolate(a, .25f).value());
      CHECK(mixed != b.interpolate(a, .5f).value());
      CHECK(mixed.interpolate(a, 0).failed());
      CHECK(a.interpolate(mixed, 1).failed());
      CHECK(latest->submits == 1);
      auto old = versions[1];
      ready.reset();
      CHECK(old.size() == 41);
      CHECK(d.contains(mixed.group()));
      CHECK(d.contains(old.group()));
      CHECK(request.try_take(d)->failed());
    }
    SECTION("姿态缓存只复用同设备、同容量且没有版本或命令保活的页") {
      using matrix = caors::math::mat4_t<float>;
      matrix joints[]{matrix{1.f}, matrix{1.f}};
      rd::palette_cache cache;
      auto complete = [&](rd::palette_request request) {
        auto before = latest->submits;
        for (int i = 0; i < 10 && latest->submits == before; ++i) {
          root.poll();
          REQUIRE_FALSE(request.try_take(d));
        }
        REQUIRE(latest->submits == before + 1);
        impl::latest_commands->safe = true;
        root.poll();
        auto result = request.try_take(d);
        REQUIRE(result);
        REQUIRE(result->ok());
        return result->value();
      };
      auto upload = [&](unsigned count) {
        return complete(
            rd::palette_request::begin(d, std::span(joints).first(count), &cache).value());
      };
      auto first = upload(1);
      auto group = first.group();
      auto snapshot = first;
      first = {};
      joints[0][3][0] = 3;
      auto second = upload(1);
      CHECK(second.group() != group);
      snapshot = {};
      auto reused = upload(1);
      CHECK(reused.group() == group);
      CHECK(latest->buffer_upload_bytes == 144);
      reused = {};
      SECTION("不同尺寸不能复用，清空缓存不撤销快照") {
        auto larger = upload(2);
        CHECK(larger.group() != group);
        cache = {};
        CHECK_FALSE(d.contains(group));
        CHECK(d.contains(second.group()));
        CHECK(d.contains(larger.group()));
      }
      SECTION("其他设备不会取走本设备的空闲页") {
        auto request = rd::palette_request::begin(peer, {joints, 1}, &cache).value();
        CHECK(request.try_take(d)->failed());
        auto same = upload(1);
        CHECK(same.group() == group);
      }
      SECTION("取消已提交的更新不能让在途页重新进入缓存") {
        {
          auto request = rd::palette_request::begin(d, {joints, 1}, &cache).value();
          REQUIRE_FALSE(request.try_take(d));
          REQUIRE(latest->submits == 4);
        }
        CHECK_FALSE(d.contains(group));
        impl::latest_commands->safe = true;
        root.poll();
        CHECK(upload(1).group() != group);
      }
      SECTION("录制和提交保活结束后才可复用") {
        auto image = d.request_texture(
            {8, 8, 1, 1, texture_format::rgba8_unorm, texture_usage::render_attachment});
        root.poll();
        auto color = std::move(*image.try_take()).value();
        auto pending = d.request_texture_view(color.ref(), {});
        root.poll();
        auto view = std::move(*pending.try_take()).value();
        auto version = upload(1);
        REQUIRE(version.group() == group);
        auto encoder = d.create_command_encoder().value();
        REQUIRE(encoder.begin_render_pass(view.ref(), attachment_load::clear, group).ok());
        REQUIRE(encoder.end_pass().ok());
        auto commands = std::move(encoder).finish().value();
        version = {};
        const bool submit = GENERATE(false, true);
        if (submit)
          REQUIRE(d.default_queue().submit(commands).accepted());
        auto request = rd::palette_request::begin(d, {joints, 1}, &cache).value();
        if (submit) {
          impl::latest_commands->safe = true;
          root.poll();
        }
        commands = {};
        auto other = complete(std::move(request));
        CHECK(other.group() != group);
        auto next = upload(1);
        CHECK(next.group() == group);
      }
    }
    SECTION("紧凑批次受缓冲容量限制，跨批次保留旧版本") {
      using matrix = caors::math::mat4_t<float>;
      matrix joint{1.f};
      std::array<rd::palette_matrices, 342> poses;
      poses.fill({&joint, 1});
      CHECK(rd::palette_batch_request::begin(d, poses).failed());
      auto batch = rd::palette_batch_request::begin(d, std::span(poses).first(341)).value();
      for (unsigned i = 0; i < 80 && !latest->submits; ++i) {
        root.poll();
        REQUIRE_FALSE(batch.try_take(d));
      }
      REQUIRE(latest->submits == 1);
      CHECK(latest->buffer_upload_bytes == 341 * 48);
      impl::latest_commands->safe = true;
      root.poll();
      auto ready = batch.try_take(d);
      REQUIRE(ready);
      REQUIRE(ready->ok());
      REQUIRE(ready->value().size() == 341);
      auto old = ready->value().back();
      ready.reset();
      joint[3][0] = 4;
      auto fresh = rd::palette_request::begin(d, {&joint, 1}).value();
      for (unsigned i = 0; i < 10 && latest->submits < 2; ++i) {
        root.poll();
        REQUIRE_FALSE(fresh.try_take(d));
      }
      REQUIRE(latest->submits == 2);
      impl::latest_commands->safe = true;
      root.poll();
      auto newer = fresh.try_take(d);
      REQUIRE(newer);
      REQUIRE(newer->ok());
      CHECK(newer->value().group() != old.group());
      CHECK(old.interpolate(newer->value(), .5f).failed());
      CHECK(d.contains(old.group()));
      CHECK(d.contains(old.layout()));
    }
    SECTION("不同长度的姿态按序交付，在途取消不提前释放资源") {
      using matrix = caors::math::mat4_t<float>;
      matrix joints[]{matrix{1.f}, matrix{1.f}};
      rd::palette_matrices poses[]{std::span(joints).first(1), joints};
      auto batch = rd::palette_batch_request::begin(d, poses).value();
      caors::async_runtime runtime;
      caors::manual_executor render{4, 4};
      auto task = runtime.root_scope()
                      .spawn(await_compound(std::move(batch)), caors::executor_ref{render})
                      .value();
      latest->busy = true;
      for (int i = 0; i < 8 && !latest->buffer_upload_bytes; ++i) {
        render.poll();
        root.poll();
      }
      CHECK(latest->submits == 0);
      REQUIRE(latest->buffer_upload_bytes == 144);
      latest->busy = false;
      root.poll();
      render.poll();
      REQUIRE(latest->submits == 1);
      CHECK(latest->buffer_upload_bytes == 144);
      const bool cancel = GENERATE(false, true);
      if (cancel) {
        REQUIRE(task.request_cancel());
        render.poll();
        CHECK(d.memory_usage().value().resources.backing > 0);
      }
      impl::latest_commands->safe = true;
      for (int i = 0; i < 8; ++i) {
        root.poll();
        render.poll();
      }
      REQUIRE(task.ready());
      auto result = std::move(task).try_get().value();
      if (cancel) {
        CHECK(result.failed());
      } else {
        REQUIRE(result.ok());
        REQUIRE(result->size() == 2);
        CHECK((*result)[0].size() == 1);
        CHECK((*result)[1].size() == 2);
        CHECK((*result)[0].interpolate((*result)[1], .5f).failed());
      }
      runtime.close();
      render.close();
    }
    SECTION("错误布局和越界索引在申请前失败") {
      streams[0].stride = 10;
      CHECK(start().failed());
      streams[0].stride = 12;
      streams[1].bytes = bytes.first(35);
      CHECK(start().failed());
      streams[1].bytes = bytes;
      indices[2] = 3;
      CHECK(start().failed());
      indices[2] = 2;
      desc.indices->bytes = desc.indices->bytes.first(5);
      CHECK(start().failed());
      desc.indices.reset();
      desc.streams = {};
      CHECK(start().failed());
      CHECK(latest->submits == 0);
    }
    SECTION("申请中取消及分配失败") {
      auto first = start().value();
      first.cancel();
      first.cancel();
      CHECK(first.try_take(d)->failed());
      auto op = start().value();
      impl::last_buffer->code = caors::errc::out_of_memory;
      root.poll();
      REQUIRE(op.try_take(d)->error().code() == caors::make_error_code(caors::errc::out_of_memory));
      CHECK(latest->submits == 0);
    }
    SECTION("容量恢复后只提交一次，取消不提前释放缓冲") {
      values[0] = 1.25f;
      std::array<std::byte, 80> expected{};
      std::memcpy(expected.data(), values, sizeof(values));
      std::memcpy(expected.data() + sizeof(values), values, sizeof(values));
      std::memcpy(expected.data() + 2 * sizeof(values), indices, sizeof(indices));
      auto first = start().value();
      auto second = start().value();
      values[0] = 0;
      indices[2] = 0;
      attrs[0].location = 1;
      CHECK_FALSE(first.try_take(d));
      root.poll();
      REQUIRE_FALSE(first.try_take(d));
      auto* a = impl::latest_commands;
      REQUIRE_FALSE(second.try_take(d));
      auto* b = impl::latest_commands;
      REQUIRE(a != b);
      // 录制发生在调用方改写输入之后，快照仍需保留原数据和两字节零填充。
      for (auto* commands : {a, b}) {
        REQUIRE(commands->uses.size() == 1);
        REQUIRE(commands->uses.front().size == expected.size());
        CHECK(std::equal(expected.begin(), expected.end(), commands->upload_prefix.begin()));
      }
      first.cancel();
      CHECK(d.memory_usage().value().resources.in_flight == 80);
      CHECK(latest->submits == 1);
      a->safe = true;
      root.poll();
      auto op = std::move(second);
      CHECK(second.try_take(d)->failed());
      CHECK(op.try_take(peer)->failed());
      REQUIRE_FALSE(op.try_take(d));
      REQUIRE_FALSE(op.try_take(d));
      CHECK(latest->submits == 2);
      b->safe = true;
      root.poll();
      auto ready = op.try_take(d);
      REQUIRE(ready);
      REQUIRE(ready->ok());
      auto& geo = ready->value();
      REQUIRE(geo.streams().size() == 2);
      CHECK(geo.streams()[1].offset == 36);
      REQUIRE(geo.indices());
      CHECK(geo.indices()->offset == 72);
      CHECK(geo.indices()->count == 3);
      CHECK(rd::mesh::create(d, geo).ok());
      CHECK(op.try_take(d)->failed());
    }
    SECTION("挂起期间移动设备并复用旧变量，重试仍使用原队列") {
      caors::async_runtime runtime;
      caors::manual_executor render{2, 1};
      auto task = runtime.root_scope()
                      .spawn(await_compound(start().value()), caors::executor_ref{render})
                      .value();
      REQUIRE(render.poll() == 1);
      auto original = std::move(d);
      d = std::move(peer);
      latest->busy = true;
      root.poll();
      REQUIRE(render.poll() == 1);
      latest->busy = false;
      CHECK(render.poll() == 0);
      CHECK(latest->submits == 0);
      root.poll();
      REQUIRE(render.poll() == 1);
      REQUIRE(latest->submits == 1);
      impl::latest_commands->safe = true;
      root.poll();
      REQUIRE(render.poll() == 1);
      REQUIRE(task.ready());
      auto result = std::move(task).try_get().value();
      REQUIRE(result.ok());
      CHECK(rd::mesh::create(original, *result).ok());
      CHECK(rd::mesh::create(d, *result).failed());
      d = std::move(original);
      CHECK(runtime.drained());
      render.close();
    }
    SECTION("等待缓冲时协程取消，无需提交") {
      caors::async_runtime runtime;
      caors::manual_executor render{4, 4};
      auto task = runtime.root_scope()
                      .spawn(await_compound(start().value()), caors::executor_ref{render})
                      .value();
      REQUIRE(render.poll() == 1);
      REQUIRE(task.request_cancel());
      render.poll();
      CHECK(task.ready());
      runtime.close();
      // 等待者可先取消，缓冲生产者仍须由设备推进至排空。
      for (int i = 0; i < 8 && !runtime.drained(); ++i) {
        root.poll();
        render.poll();
      }
      CHECK(runtime.drained());
      CHECK(std::move(task).try_get().value().failed());
      CHECK(latest->submits == 0);
      render.close();
    }
    SECTION("丢失设备不交付在途几何") {
      auto op = start().value();
      root.poll();
      REQUIRE_FALSE(op.try_take(d));
      auto* work = impl::latest_commands;
      work->mapping = true;
      work->lost = true;
      root.poll();
      CHECK(d.close_status().device_lost());
      auto result = op.try_take(d);
      REQUIRE(result);
      CHECK(result->failed());
      work->mapping = false;
      work->safe = true;
    }
  }
  root.poll();
  // 注入异步终止后设备不再接受查询，下面仍须检查关闭排空。
  if (injected_failure)
    CHECK(d.memory_usage().failed());
  else
    CHECK(d.memory_usage().value().resources.backing == 0);
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("标准 Forward 在上传前检查逐顶点流和实例保留位置", "[rendering_device]") {
  namespace rd = granit::rendering;
  using enum rd::forward_layout_issue;
  vertex_stream_layout streams[] = {{12}, {12}};
  vertex_attribute fields[] = {{0, 0, 0, vertex_format::float3}, {1, 1, 0, vertex_format::float3}};
  auto check = [&] { return rd::check_forward_layout(vertex_layout{streams, fields}); };
  CHECK(check() == none);
  auto mapped = rd::forward_inputs::mapped;
  CHECK(rd::check_forward_layout(vertex_layout{streams, fields}, mapped) == missing_uv);
  vertex_stream_layout interleaved[] = {{48}};
  vertex_attribute attributes[] = {{0, 0, 0, vertex_format::float3},
                                   {1, 0, 12, vertex_format::float3},
                                   {2, 0, 24, vertex_format::float2},
                                   {3, 0, 32, vertex_format::float4}};
  auto preflight = [&] {
    return rd::check_forward_layout(vertex_layout{interleaved, attributes}, mapped);
  };
  auto textured = rd::forward_inputs::textured;
  auto uv_only = [&] {
    return rd::check_forward_layout(vertex_layout{interleaved, std::span(attributes).first(3)},
                                    textured);
  };
  CHECK(rd::check_forward_layout(vertex_layout{streams, fields}, textured) == missing_uv);
  CHECK(uv_only() == none);
  CHECK(preflight() == none);
  attributes[2].format = vertex_format::float3;
  CHECK(preflight() == invalid_uv);
  CHECK(uv_only() == invalid_uv);
  attributes[2].format = vertex_format::float2;
  attributes[3].format = vertex_format::float3;
  CHECK(preflight() == invalid_tangent);
  attributes[3].location = 4;
  CHECK(preflight() == missing_tangent);
  streams[1].per_instance = true;
  CHECK(check() == instance_stream);
  streams[1] = {2052};
  CHECK(check() == invalid_layout);
  streams[1] = {12};
  fields[1].offset = 4;
  CHECK(check() == invalid_layout);
  fields[1].offset = 0;
  fields[1].stream = 2;
  CHECK(check() == invalid_layout);
  fields[1].stream = 1;
  fields[1].location = 8;
  CHECK(check() == reserved_location);
  fields[1].location = 2;
  CHECK(check() == missing_normal);
  fields[1].location = 1;
  fields[0].location = 2;
  CHECK(check() == missing_position);
  fields[0].location = 0;
  fields[0].format = vertex_format::float2;
  CHECK(check() == invalid_position);
  vertex_stream_layout excess[8]{};
  CHECK(rd::check_forward_layout(vertex_layout{excess, fields}) == too_many_streams);
}
TEST_CASE("深度附件保留按提交顺序校验，拒绝跨设备和不匹配的视图", "[rendering_device]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    constexpr auto depth = texture_format::depth32_float;
    auto make = [&](device& owner, texture_format format, std::uint32_t width) {
      auto req = owner.request_texture({width, 8, 1, 1, format, texture_usage::render_attachment});
      root.poll();
      auto image = std::move(*req.try_take()).value();
      auto pending = owner.request_texture_view(image.ref(), {});
      root.poll();
      return std::move(*pending.try_take()).value();
    };
    auto bad = d.request_texture({8, 8, 1, 1, depth, texture_usage::copy_src});
    root.poll();
    REQUIRE(bad.try_take()->failed());
    auto color = make(d, texture_format::rgba8_unorm, 8);
    auto z = make(d, depth, 8);
    auto small = make(d, depth, 4);
    auto foreign = make(peer, depth, 8);
    auto e = d.create_command_encoder().value();
    CHECK(e.begin_render_pass(z.ref()).failed());
    CHECK(e.begin_render_pass({}, attachment_load::clear, {}, {z.ref()}).failed());
    CHECK(e.begin_depth_pass({}).failed());
    CHECK(e.begin_depth_pass({foreign.ref()}).failed());
    CHECK(e.begin_depth_pass({color.ref()}).failed());
    CHECK(e.begin_depth_pass({z.ref(), attachment_load::clear, -1.f}).failed());
    for (auto ref : {small.ref(), foreign.ref(), color.ref()})
      CHECK(e.begin_render_pass(color.ref(), attachment_load::clear, {}, {ref}).failed());
    CHECK(e.begin_render_pass(color.ref(), attachment_load::clear, {},
                              {z.ref(), attachment_load::clear, 1.25f})
              .failed());
    bool depth_only = GENERATE(false, true);
    auto record_depth = [&](attachment_load load) {
      if (depth_only) {
        REQUIRE(e.begin_depth_pass({z.ref(), load}).ok());
        CHECK(e.begin_depth_pass({z.ref()}).failed());
      } else {
        REQUIRE(e.begin_render_pass(color.ref(), attachment_load::clear, {}, {z.ref(), load}).ok());
      }
      REQUIRE(e.end_pass().ok());
      auto cmd = std::move(e).finish().value();
      e = d.create_command_encoder().value();
      return cmd;
    };
    auto* preserve_work = impl::latest_commands;
    auto preserve = record_depth(attachment_load::load);
    auto* clear_work = impl::latest_commands;
    auto clear = record_depth(attachment_load::clear);
    auto q = d.default_queue();
    auto rejected = q.submit(preserve);
    CHECK(rejected.issue == submit_issue::uninitialized_read);
    CHECK(rejected.status == submit_status::rejected_reusable);
    z.reset();
    color.reset();
    REQUIRE(q.submit(clear).status == submit_status::accepted);
    clear_work->safe = true;
    root.poll();
    REQUIRE(q.submit(preserve).status == submit_status::accepted);
    preserve_work->safe = true;
    root.poll();
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("管线回读复制名称与键并检查前置输出和子资源", "[rendering_device]") {
  namespace rd = granit::rendering;
  namespace rg = granit::render_graph;
  struct producer {
    rd::key<rg::version> output;
    rd::readiness prepare(const rd::feature_input&) const { return rd::readiness::ready; }
    bool build(const rd::feature_input&, rd::blackboard& board, rg::builder& graph) const {
      auto usage = texture_usage::render_attachment | texture_usage::copy_src;
      auto t =
          graph.create_texture("image", {8, 4, 2, 2, texture_format::rgba8_unorm, usage}).value();
      return board.put(output, graph.clear_texture("clear", t, 1, 1).value());
    }
  };
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    rd::frame frame{1, 1, 1, 8, 4, texture_format::rgba8_unorm};
    rd::pipeline_definition def;
    rd::key<rg::version> key;
    def.add(rd::requirement::required, [key](const device&) { return producer{key}; });
    SECTION("输入键不匹配") {
      def.add_texture_readback("read", {}, 1, 1);
      auto failure = def.instantiate(d).value().build(d, frame).error();
      CHECK(failure.code == rd::pipeline_issue::required_feature);
      CHECK(failure.index == 1);
      CHECK(failure.reason == rd::readiness::missing_input);
    }
    SECTION("未写入的层") {
      def.add_texture_readback("read", key, 1, 0);
      auto failure = def.instantiate(d).value().build(d, frame).error();
      CHECK(failure.code == rd::pipeline_issue::build);
      CHECK(failure.index == 1);
    }
    SECTION("每次实例化均可独立读取") {
      char name[] = "read";
      def.add_texture_readback(name, key, 1, 1);
      name[0] = 'X';
      for (int i = 0; i < 2; ++i) {
        auto built = def.instantiate(d).value().build(d, frame).value();
        REQUIRE(built.plan.order().size() == 2);
        CHECK(built.plan.order().back() == "read");
        CHECK(built.plan.validate_recording().ok());
      }
    }
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("管线实例独立准备，历史只发布已完成的同代输出", "[rendering_device]") {
  namespace rd = granit::rendering;
  namespace rg = granit::render_graph;
  struct feature {
    bool* found;
    unsigned attempts{};
    rd::readiness prepare(const rd::feature_input& ctx) {
      *found = ctx.history.has_value();
      return attempts++ ? rd::readiness::ready : rd::readiness::pending;
    }
    bool build(const rd::feature_input&, rd::blackboard& board, rg::builder& graph) {
      rd::key<int> k;
      CHECK(board.put(k, 1));
      CHECK_FALSE(board.put(k, 2));
      CHECK(*board.get(k) == 1);
      auto pass = graph.add_pass("output").value();
      auto buf = graph.create_buffer("buf", 16, buffer_usage::copy_dst).value();
      auto dst = graph.write(pass, buf, rg::write_mode::discard, {}, rg::coverage::full).value();
      return graph.output(dst).ok() &&
             graph
                 .record(pass, dst,
                         [](const auto& v, rg::recorder& r) { r.clear_buffer(v, {0, 16}); })
                 .ok();
    }
  };
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto peer = open_ready(root);
  bool found = false;
  rd::pipeline_definition def;
  def.add(rd::requirement::required, [&found](const device&) { return feature{&found}; });
  auto a = def.instantiate(d).value();
  auto b = def.instantiate(d).value();
  rd::frame f{1, 4, 8, 3, 2, texture_format::rgba8_unorm};
  rd::view observed;
  f.scene_view = &observed;
  CHECK(a.build(d, f).error().code == rd::pipeline_issue::invalid_frame);
  rd::scene world(1);
  REQUIRE(world.replace({1, 0}, {}).ok());
  auto source = world.publish().value();
  REQUIRE(observed.consume(source, {}, {4, 2}).ok());
  CHECK(a.build(d, f).error().code == rd::pipeline_issue::invalid_frame);
  REQUIRE(observed.consume(source, {}, {3, 2}).ok());
  CHECK(a.build(d, f).error().reason == rd::readiness::pending);
  auto first = a.build(d, f).value();
  CHECK(b.build(d, f).error().reason == rd::readiness::pending);
  auto other = b.build(d, f).value();
  f.scene_view = nullptr;
  auto req =
      d.request_texture({3, 2, 1, 1, f.format, texture_usage::copy_dst | texture_usage::sampled});
  root.poll();
  auto image = std::move(*req.try_take()).value();
  auto ref = image.ref();
  auto encoder = d.create_upload_batch().value();
  std::array<std::byte, 32> bytes{};
  REQUIRE(encoder.upload_texture(ref, {0, 0, 0, 0, 3, 2}, {4, 16}, bytes).ok());
  auto cmd = std::move(encoder).finish().value();
  auto submit = d.default_queue().submit(cmd);
  REQUIRE(submit.observer);
  auto& done = *submit.observer;
  CHECK_FALSE(a.publish_history(d, first, done, std::move(image)));
  impl::latest_commands->safe = true;
  root.poll();
  REQUIRE(done.status()->ok());
  CHECK_FALSE(a.publish_history(d, other, done, std::move(image)));
  CHECK_FALSE(a.publish_history(peer, first, done, std::move(image)));
  REQUIRE(a.publish_history(d, first, done, std::move(image)));
  ++f.serial;
  REQUIRE(b.build(d, f).ok());
  CHECK_FALSE(found);
  bool continuous = false;
  SECTION("正常连续帧") { continuous = true; }
  SECTION("跳帧") { ++f.serial; }
  SECTION("切镜") { f.cut = true; }
  SECTION("投影") { ++f.projection; }
  SECTION("相机") { ++f.camera; }
  SECTION("尺寸") { ++f.width; }
  {
    auto next = a.build(d, f).value();
    CHECK(found == continuous);
    CHECK(d.contains(ref) == continuous);
    ++f.serial;
    CHECK(a.build(d, f).ok());
    CHECK_FALSE(found);
    CHECK(d.contains(ref) == continuous);
  }
  CHECK_FALSE(d.contains(ref));
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("后处理协程按完成通知恢复并在退出时解绑所有分支", "[rendering_device]") {
  namespace rd = granit::rendering;
  enum mode {
    success,
    early,
    cancel,
    notified,
    rejected,
    closed,
    mismatch,
    vertex,
    fragment,
    stop
  };
  const auto path = GENERATE(success, early, cancel, notified, rejected, closed, mismatch, vertex,
                             fragment, stop);
  CAPTURE(path);
  auto root = create_instance().value();
  {
    auto peer = open_ready(root);
    auto d = open_ready(root);
    latest->reject_shader = path == vertex ? 1 : path == fragment ? 2 : 0;
    auto request = rd::post_request::begin(d, portable::standard(), rd::post_effect::encode_srgb,
                                           texture_format::rgba8_unorm)
                       .value();
    caors::async_runtime runtime;
    caors::manual_executor render{2, path == rejected ? 0u : 1u};
    if (path == mismatch) {
      auto wrong = rd::post_request::begin(d, portable::standard(), rd::post_effect::encode_srgb,
                                           texture_format::rgba8_unorm)
                       .value();
      CHECK(wrong.try_take(peer)->error() == rd::material_issue::device_mismatch);
      d.request_close();
    }
    auto task = runtime.root_scope()
                    .spawn(await_compound(std::move(request)), caors::executor_ref{render})
                    .value();
    auto moved = std::move(d);
    CHECK(request.try_take(moved)->error() == rd::material_issue::stale);
    if (path == closed)
      runtime.close();
    if (path == early)
      REQUIRE(task.request_cancel());
    REQUIRE(render.poll() == 1);
    CHECK(render.poll() == 0);
    if (path == stop)
      moved.request_close();
    if (path == cancel || path == notified) {
      root.poll();
      REQUIRE(render.poll() == 1);
      REQUIRE_FALSE(task.ready());
      // 在三个并行请求仍等待或已通知但尚未恢复时取消。
      if (path == notified)
        root.poll();
      REQUIRE(task.request_cancel());
      CHECK(render.poll() == 1);
    }
    for (int i = 0; i < 8 && !task.ready(); ++i) {
      root.poll();
      CHECK(render.poll() <= 1);
      CHECK(render.poll() == 0);
    }
    REQUIRE(task.ready());
    auto outcome = std::move(task).try_get();
    // 首次执行前由 Caors 直接取消外层任务，此时尚未进入 Granit 的等待逻辑。
    if (path == early) {
      REQUIRE(outcome.failed());
      CHECK(outcome.error().code == caors::operation_errc::cancelled);
    } else {
      REQUIRE(outcome.ok());
      auto& result = outcome.value();
      if (path == success) {
        REQUIRE(result.ok());
        CHECK(result->to_surface(rd::key<granit::render_graph::version>{}).ok());
        CHECK(result->to_surface(rd::key<granit::render_graph::version>{}, pixel_extent{0, 32})
                  .failed());
      } else if (path == closed) {
        CHECK(std::get<caors::submit_error>(result.error()) == caors::submit_error::closed);
      } else if (path == mismatch || path == stop || path == vertex || path == fragment) {
        CHECK(std::get<rd::material_issue>(result.error()) ==
              (path == mismatch || path == stop ? rd::material_issue::device_mismatch
                                                : rd::material_issue::allocation_failed));
      } else {
        CHECK(std::get<caors::operation_failure>(result.error()).code ==
              (path == rejected ? caors::operation_errc::no_permit
                                : caors::operation_errc::cancelled));
      }
    }
    runtime.close();
    root.poll();
    CHECK(render.poll() == 0);
    CHECK(runtime.drained());
    render.close();
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("队列等待仅在推进后重试，交付原始回执", "[rendering_device]") {
  enum mode { accept, cancel, close };
  auto path = GENERATE(accept, cancel, close);
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto opening = d.request_buffer({16, buffer_usage::copy_dst});
    root.poll();
    auto buffer = std::move(*opening.try_take()).value();
    auto encoder = d.create_command_encoder().value();
    std::array<std::byte, 16> bytes{};
    REQUIRE(encoder.upload_buffer(buffer.ref(), 0, bytes).ok());
    auto command = std::move(encoder).finish().value();
    latest->busy = true;
    caors::async_runtime runtime;
    caors::manual_executor render{2, 1};
    auto task = runtime.root_scope()
                    .spawn(await_compound(submit_request{d.default_queue(), std::move(command)}),
                           caors::executor_ref{render})
                    .value();
    REQUIRE(render.poll() == 1);
    CHECK(render.poll() == 0);
    CHECK(latest->submits == 0);
    if (path == cancel)
      REQUIRE(task.request_cancel());
    if (path == close)
      d.request_close();
    latest->busy = false;
    if (path != cancel)
      root.poll();
    REQUIRE(render.poll() == 1);
    REQUIRE(task.ready());
    auto result = std::move(task).try_get().value();
    if (path == cancel) {
      CHECK(std::get<caors::operation_failure>(result.error()).code ==
            caors::operation_errc::cancelled);
    } else if (path == close) {
      CHECK(result->issue == submit_issue::closed);
    } else {
      REQUIRE(result->accepted());
      CHECK_FALSE(result->observer->status());
      impl::latest_commands->safe = true;
    }
    root.poll();
    CHECK(latest->submits == (path == accept ? 1u : 0u));
    CHECK(render.poll() == 0);
    CHECK(runtime.drained());
    render.close();
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("Forward 等待随视图移动，取消归还等待权，失效隔离下一轮", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto finish = [&](auto request) {
      for (int i = 0; i < 16; ++i) {
        root.poll();
        auto before = latest->submits;
        auto value = request.try_take(d);
        if (latest->submits != before)
          impl::latest_commands->safe = true;
        if (value) {
          REQUIRE(value->ok());
          return std::move(*value).value();
        }
      }
      FAIL("准备超时");
    };
    std::array<caors::vec3, 24> faces;
    faces.fill(caors::vec3{1});
    auto env =
        finish(rd::environment_request(d, rd::environment_asset::bake(2, faces, 16).value()));
    auto tone = finish(rd::post_request::begin(d, portable::standard(), rd::post_effect::tone_map,
                                               texture_format::rgba8_unorm)
                           .value());
    const auto depth_mode = GENERATE(0, 1, 2);
    latest->depth_comparison = depth_mode != 0;
    latest->reject_sampled_depth = depth_mode == 2;
    for (float step :
         {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
      auto bad = rd::forward_renderer::create(d, portable::standard(), tone, {env},
                                              {.opaque_depth_step = step});
      REQUIRE(bad.failed());
      CHECK(bad.error() == rd::material_issue::invalid_parameter);
    }
    CHECK(rd::forward_renderer::create(d, portable::standard(), tone, {env},
                                       {.opaque_depth_step = 4.f, .depth_prepass = true})
              .ok());
    auto created = rd::forward_renderer::create(d, portable::standard(), tone, {env});
    REQUIRE(created.ok());
    auto renderer = created.value();
    rd::scene world(1);
    REQUIRE(world.replace({1, 1}, {}).ok());
    auto source = world.publish().value();
    rd::view view;
    REQUIRE(view.consume(source, {}, {16, 16}).ok());
    rd::forward_view_state state;
    REQUIRE(renderer.begin(d, state, {view}).ok());
    caors::async_runtime runtime;
    caors::manual_executor render{4, 4};
    auto start = [&](auto& target) {
      return runtime.root_scope()
          .spawn(await_compound(target.wait()), caors::executor_ref{render})
          .value();
    };
    auto first = start(state);
    REQUIRE(render.poll() == 1);
    REQUIRE_FALSE(first.ready());
    auto moved = std::move(state);
    CHECK(moved.try_take(d)->error() == rd::material_issue::not_ready);
    auto duplicate = start(moved);
    REQUIRE(render.poll() == 1);
    CHECK(std::get<rd::material_issue>(std::move(duplicate).try_get().value().error()) ==
          rd::material_issue::not_ready);
    REQUIRE(first.request_cancel());
    REQUIRE(render.poll() == 1);
    CHECK(std::get<caors::operation_failure>(std::move(first).try_get().value().error()).code ==
          caors::operation_errc::cancelled);
    auto second = start(moved);
    REQUIRE(render.poll() == 1);
    REQUIRE_FALSE(second.ready());
    moved.invalidate();
    const bool queued_mode = GENERATE(false, true);
    rd::forward_input input{view};
    if (queued_mode)
      input.uploads = upload_policy::queued;
    REQUIRE(renderer.begin(d, moved, input).ok());
    REQUIRE(render.poll() == 1);
    CHECK(std::get<rd::material_issue>(std::move(second).try_get().value().error()) ==
          rd::material_issue::stale);
    CHECK_FALSE(moved.try_take(d));
    // 场景请求已建立，阴影视图仍在途。此时接管等待不能漏掉视图或天空上传的通知。
    auto resumed = start(moved);
    auto initial = latest->submits;
    for (int i = 0; i < 32 && !resumed.ready(); ++i) {
      root.poll();
      auto before = latest->submits;
      render.poll();
      if (!queued_mode && latest->submits != before)
        impl::latest_commands->safe = true;
    }
    REQUIRE(resumed.ready());
    REQUIRE(latest->submits == initial + 1);
    if (queued_mode) {
      CHECK_FALSE(impl::latest_commands->safe);
      impl::latest_commands->safe = true;
      root.poll();
    }
    auto recipe = std::move(resumed).try_get().value();
    REQUIRE(recipe.ok());
    CHECK((latest->comparison_samplers != 0) == (depth_mode == 1));
    CHECK(recipe->paths().depth_shadows == (depth_mode == 1
                                                ? rd::forward_path::enabled
                                                : rd::forward_path::depth_shadows_unavailable));
    CHECK(recipe->paths().direct_surface == rd::forward_path::disabled);
    CHECK(recipe->paths().depth_prepass == rd::forward_path::disabled);
    CHECK(recipe->direct_readback().error() == rd::material_issue::incompatible);
    CHECK(recipe->to_surface(tone).failed());
    auto encode =
        finish(rd::post_request::begin(d, portable::standard(), rd::post_effect::encode_srgb,
                                       texture_format::rgba8_unorm)
                   .value());
    rd::blackboard board;
    const rd::frame frame{};
    rd::feature_input ctx{d, frame, board, {}};
    REQUIRE(board.put(recipe->hdr, granit::render_graph::version{}));
    CHECK(recipe->to_surface(encode).value().prepare(ctx) == rd::readiness::ready);
    CHECK(
        encode.to_surface(recipe->color, pixel_extent{127, 79}, rd::surface_filter::bilinear).ok());
    CHECK(encode.to_surface(recipe->color, {}, rd::surface_filter::bilinear).failed());
    recipe->color = {};
    auto separate = recipe->to_surface(encode).value();
    CHECK(separate.prepare(ctx) == rd::readiness::missing_input);
    REQUIRE(board.put(recipe->color, granit::render_graph::version{}));
    CHECK(separate.prepare(ctx) == rd::readiness::ready);
    if (depth_mode != 0 && !queued_mode) {
      // 旧配方仍持有原纹理。调整尺寸后，覆盖两个方向的格式与布局切换。
      latest->reject_sampled_depth = depth_mode == 1;
      const auto samplers = latest->comparison_samplers;
      input.shadows.resolution = 1024;
      input.window = tone;
      CHECK(renderer.begin(d, moved, input).failed());
      input.window = encode;
      REQUIRE(renderer.begin(d, moved, input).ok());
      auto next = finish(std::move(moved));
      CHECK(latest->comparison_samplers == samplers + (depth_mode == 2 ? 1u : 0u));
      CHECK_FALSE(next.direct_surface());
      CHECK(next.paths().direct_surface == rd::forward_path::empty_scene);
      CHECK(next.paths().depth_shadows == (depth_mode == 2
                                               ? rd::forward_path::enabled
                                               : rd::forward_path::depth_shadows_unavailable));
      CHECK(recipe->paths().direct_surface == rd::forward_path::disabled);
    }
    moved.invalidate();
    CHECK(runtime.drained());
    render.close();
  }
  root.request_close();
  for (int i = 0; i < 12 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("环境上传仅在设备推进后重试，接纳后只等完成", "[rendering_device]") {
  namespace rd = granit::rendering;
  enum mode { success, cancel_busy, cancel_sent, failed, mismatch, stop };
  const auto path = GENERATE(success, cancel_busy, cancel_sent, failed, mismatch, stop);
  CAPTURE(path);
  auto root = create_instance().value();
  {
    auto peer = open_ready(root);
    auto d = open_ready(root);
    std::array<caors::vec3, 24> faces;
    faces.fill(caors::vec3{1});
    rd::environment_request request(d, rd::environment_asset::bake(2, faces, 16).value());
    caors::async_runtime runtime;
    caors::manual_executor render{2, 1};
    if (path == mismatch) {
      rd::environment_request wrong(d, rd::environment_asset::bake(2, faces, 16).value());
      CHECK(wrong.try_take(peer)->error() == rd::environment_issue::device);
      d.request_close();
    }
    auto task = runtime.root_scope()
                    .spawn(await_compound(std::move(request)), caors::executor_ref{render})
                    .value();
    latest->busy = true;
    REQUIRE(render.poll() == 1);
    if (path != mismatch) {
      for (int i = 0; i < 3; ++i) {
        root.poll();
        CHECK(render.poll() == 1);
        CHECK(render.poll() == 0);
        CHECK_FALSE(task.ready());
      }
      CHECK(latest->submits == 0);
      if (path == cancel_busy)
        REQUIRE(task.request_cancel());
      if (path == stop)
        d.request_close();
      latest->busy = false;
      CHECK(render.poll() == (path == cancel_busy ? 1 : 0));
      root.poll();
      CHECK(render.poll() == (path == cancel_busy ? 0 : 1));
      if (path != cancel_busy && path != stop) {
        REQUIRE(latest->submits == 1);
        root.poll();
        CHECK(render.poll() == 0);
        if (path == cancel_sent) {
          REQUIRE(task.request_cancel());
          CHECK(render.poll() == 1);
        }
        impl::latest_commands->invalid = path == failed;
        impl::latest_commands->safe = true;
        root.poll();
        CHECK(render.poll() == (path == cancel_sent ? 0 : 1));
        CHECK(latest->submits == 1);
      } else
        CHECK(latest->submits == 0);
    }
    REQUIRE(task.ready());
    auto result = std::move(task).try_get().value();
    if (path == success)
      CHECK(result.ok());
    else if (path == cancel_busy || path == cancel_sent)
      CHECK(std::get<caors::operation_failure>(result.error()).code ==
            caors::operation_errc::cancelled);
    else {
      // 已接纳的提交完成失败会隔离整条时间线，沿用 try_take 首先检查设备的错误。
      CHECK(std::get<rd::environment_issue>(result.error()) == rd::environment_issue::device);
      if (path == failed)
        CHECK(d.close_status().first_fault() == close_fault::completion_failed);
    }
    CHECK(runtime.drained());
    render.close();
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("材质重发布按实际程序、附件和深度状态复用管线", "[rendering_device]") {
  namespace rd = granit::rendering;
  const bool use_async = GENERATE(false, true);
  CAPTURE(use_async);
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto* task = latest;
    auto view = [&] {
      auto image = d.request_texture({4, 4, 1, 1, {}, texture_usage::sampled});
      root.poll();
      auto owner = std::move(*image.try_take()).value();
      auto request = d.request_texture_view(owner.ref());
      root.poll();
      return std::move(*request.try_take()).value();
    };
    constexpr auto fs = shader_stage::fragment;
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, fs, 32},
                                 {0, 1, binding_kind::texture, fs}};
    shader_member fields[] = {{"opacity", 0, 0, 0, 16, 16}, {"cutoff", 0, 0, 16, 16, 16}};
    reflected_entry fragment[] = {{"main", fs, bindings, fields}};
    reflected_entry vertex[] = {{"main", shader_stage::vertex}};
    auto layout = shader_reflection::create(fragment).value();
    shader_artifact code[] = {
        {"vs", portable::artifact("fullscreen", granit::gpu::shader_format::spirv).code,
         shader_reflection::create(vertex).value()},
        {"color", portable::artifact("mask_color", granit::gpu::shader_format::spirv).code, layout},
        {"shadow", portable::artifact("mask_shadow", granit::gpu::shader_format::spirv).code,
         layout},
        {"depth", portable::artifact("mask_depth", granit::gpu::shader_format::spirv).code,
         portable::artifact("mask_depth").reflection}};
    auto lib = shader_library::load(code).value();
    auto make = [&](std::string_view name) {
      rd::parameter_desc values[] = {
          {caors::guid::from_bytes({1}), "color", "opacity", caors::vec4{1}},
          {caors::guid::from_bytes({2}), "limit", "cutoff", caors::vec4{0.5f}}};
      rd::resource_parameter_desc resources[] = {
          {caors::guid::from_bytes({3}), "mask", binding_kind::texture, {1}}};
      if (name == "depth") {
        values[0].member = "density";
        values[1].member = "threshold";
        resources[0].bindings = {3};
      }
      return rd::material_template::create(
                 {.family = "leaf",
                  .library = lib,
                  .shader = name,
                  .entry = "main",
                  .binding = name == "depth" ? 2u : 0u,
                  .parameters = values,
                  .resources = resources,
                  .alpha = rd::alpha_parameters{caors::guid::from_bytes({1}),
                                                caors::guid::from_bytes({2})}})
          .value();
    };
    auto definition = [&](std::string_view name) {
      return make(name)
          .with_program("depth", make("depth"))
          .value()
          .with_program("shadow", make("shadow"))
          .value();
    };
    rd::material_instance leaf(definition("color"));
    REQUIRE(leaf.set_alpha_mode(rd::alpha_mode::mask).ok());
    auto bind = [&] {
      auto image = view();
      rd::material_resources resource[] = {{caors::guid::from_bytes({3}), image.ref()}};
      REQUIRE(leaf.edit(d, resource).ok());
    };
    auto prepare_async = [&] {
      caors::async_runtime runtime;
      caors::manual_executor render{2, 1};
      auto work = runtime.root_scope()
                      .spawn(await_compound(leaf.prepare(d).value()), caors::executor_ref{render})
                      .value();
      const auto initial = task->submits;
      task->busy = true;
      REQUIRE(render.poll() == 1);
      for (int i = 0; i < 24 && !work.ready(); ++i) {
        task->busy = i < 4;
        CHECK(render.poll() == 0);
        root.poll();
        auto before = task->submits;
        CHECK(render.poll() <= 1);
        if (task->busy)
          CHECK(task->submits == initial);
        if (task->submits != before)
          impl::latest_commands->safe = true;
      }
      REQUIRE(work.ready());
      CHECK(task->submits == initial + 3);
      auto result = std::move(work).try_get().value();
      REQUIRE(result.ok());
      CHECK(runtime.drained());
      render.close();
      return std::move(result).value();
    };
    auto publish = [&] {
      if (use_async) {
        auto candidate = prepare_async();
        REQUIRE(leaf.publish(d, std::move(candidate)).ok());
        return leaf.current(d).value();
      }
      auto candidate = leaf.prepare(d).value();
      for (int i = 0; i < 24; ++i) {
        root.poll();
        auto before = task->submits;
        auto ready = candidate.poll(d);
        REQUIRE(ready.ok());
        if (task->submits != before)
          impl::latest_commands->safe = true;
        if (ready.value())
          break;
      }
      REQUIRE(leaf.publish(d, std::move(candidate)).ok());
      return leaf.current(d).value();
    };
    // 缓存持有弱引用，测试期间保留每份已交付的管线。
    caors::vector<graphics_pipeline> owners;
    auto pipeline = [&](rd::material m, texture_format format, depth_state state) {
      auto request =
          rd::draw_pipeline_request::begin(d, m, lib, "vs", "main", format, state).value();
      if (use_async) {
        caors::async_runtime runtime;
        caors::manual_executor render{2, 1};
        auto work = runtime.root_scope()
                        .spawn(await_compound(std::move(request)), caors::executor_ref{render})
                        .value();
        REQUIRE(render.poll() == 1);
        for (int i = 0; i < 8 && !work.ready(); ++i) {
          CHECK(render.poll() == 0);
          root.poll();
          CHECK(render.poll() <= 1);
        }
        REQUIRE(work.ready());
        auto result = std::move(work).try_get().value();
        REQUIRE(result.ok());
        owners.push_back(std::move(result).value());
        CHECK(runtime.drained());
        render.close();
        return;
      }
      for (int i = 0; i < 8; ++i) {
        root.poll();
        if (auto result = request.try_take(d)) {
          REQUIRE(result->ok());
          owners.push_back(std::move(*result).value());
          return;
        }
      }
      FAIL("绘制管线未就绪");
    };
    auto draw = [&](rd::material m) {
      pipeline(m, texture_format::rgba8_unorm, {});
      pipeline(m.program("depth").value(), texture_format::none, {compare_mode::less, true});
      pipeline(m.program("shadow").value(), texture_format::rgba8_unorm,
               {compare_mode::less, true});
    };
    auto count = impl::pipeline_creations;
    bind();
    auto first = publish();
    // 显式传入布局，确保失败来自联合预检，且不会向后端提交任何模块。
    auto before = impl::module_creations;
    auto reject = [&](binding_kind kind, std::uint64_t size, unsigned slot = 0) {
      shader_binding field[] = {{0, slot, kind, shader_stage::vertex, size}};
      reflected_entry input[] = {{"main", shader_stage::vertex, field}};
      shader_artifact changed[] = {{"vs", code[0].code, shader_reflection::create(input).value()}};
      auto candidate = shader_library::load(changed).value();
      bind_group_layout_ref groups[] = {first.layout()};
      auto result = rd::draw_pipeline_request::begin(d, first, candidate, "vs", "main",
                                                     texture_format::rgba8_unorm, {}, groups);
      REQUIRE(result.failed());
      CHECK(result.error() == rd::material_issue::incompatible);
      CHECK(impl::module_creations == before);
    };
    reject(binding_kind::uniform_buffer, 16, 2);
    reject(binding_kind::read_only_storage, 16);
    reject(binding_kind::uniform_buffer, d.binding_limits().max_uniform_binding_size + 1);
    draw(first);
    REQUIRE(impl::pipeline_creations == count + 3);
    std::optional<rd::prepared_material> old;
    if (use_async) {
      old.emplace(prepare_async());
      CHECK(leaf.current(d).value().group() == first.group());
    }
    REQUIRE(leaf.set(caors::guid::from_bytes({1}), caors::vec4{1, 0, 0, 1}).ok());
    if (old)
      CHECK(leaf.publish(d, std::move(*old)).error() == rd::material_issue::stale);
    draw(publish());
    REQUIRE(leaf.set(caors::guid::from_bytes({2}), caors::vec4{0.25f}).ok());
    draw(publish());
    bind();
    auto replacement = publish();
    CHECK(first.group() != replacement.group());
    draw(replacement);
    CHECK(impl::pipeline_creations == count + 3);
    // 只替换主入口的代码，两个附加程序保持原样。
    REQUIRE(leaf.migrate(definition("shadow")).value().applied);
    auto edited = publish();
    draw(edited);
    CHECK(impl::pipeline_creations == count + 4);
    pipeline(edited, texture_format::rgba8_unorm, {compare_mode::less, true});
    CHECK(impl::pipeline_creations == count + 4);
    pipeline(edited, texture_format::rgba8_unorm, {compare_mode::equal, false});
    pipeline(edited, texture_format::bgra8_unorm, {});
    CHECK(impl::pipeline_creations == count + 6);
    draw(first);
    CHECK(impl::pipeline_creations == count + 6);
    using side = rd::surface_sidedness;
    CHECK(first.sidedness() == side::unchanged);
    auto pending_side = leaf.prepare(d).value();
    auto initial_revision = leaf.revision();
    CHECK(leaf.set_sidedness(static_cast<side>(99)).error() ==
          rd::material_issue::invalid_parameter);
    REQUIRE(leaf.set_sidedness(side::unchanged).ok());
    CHECK(leaf.revision() == initial_revision);
    REQUIRE(leaf.set_sidedness(side::double_sided).ok());
    CHECK(leaf.revision() == initial_revision + 1);
    CHECK(leaf.publish(d, std::move(pending_side)).error() == rd::material_issue::stale);
    auto updated = publish();
    CHECK(updated.sidedness() == side::double_sided);
    CHECK(updated.program("shadow").value().sidedness() == side::double_sided);
    CHECK(first.sidedness() == side::unchanged);
  }
  root.request_close();
  for (int i = 0; i < 16; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("材质独立持有采样资源，混合修改失败回滚，最后一次清除解除设备关联",
          "[rendering_device]") {
  namespace rd = granit::rendering;
  constexpr auto tint_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90001");
  constexpr auto image_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90002");
  constexpr auto sampler_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90003");

  auto root = create_instance().value();
  std::optional<rd::material_instance> survivor;
  {
    auto d = open_ready(root);
    auto* task = latest;
    auto peer = open_ready(root);
    auto resolve = [&](auto request) {
      root.poll();
      auto result = request.try_take();
      REQUIRE(result);
      REQUIRE(result->ok());
      return std::move(*result).value();
    };
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16},
                                 {0, 1, binding_kind::texture, shader_stage::fragment},
                                 {0, 2, binding_kind::sampler, shader_stage::fragment}};
    shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
    reflected_entry entries[] = {{"main", shader_stage::fragment, bindings, members}};
    shader_artifact code[] = {{"sample",
                               portable::artifact("sample", granit::gpu::shader_format::spirv).code,
                               shader_reflection::create(entries).value()}};
    rd::parameter_desc fields[] = {{tint_id, "color", "tint", caors::vec4{1, 0, 0, 1}}};
    rd::resource_parameter_desc resources[] = {{image_id, "image", binding_kind::texture, {1}},
                                               {sampler_id, "filter", binding_kind::sampler, {2}}};
    auto definition = rd::material_template::create({.family = "a",
                                                     .library = shader_library::load(code).value(),
                                                     .shader = "sample",
                                                     .entry = "main",
                                                     .binding = 0,
                                                     .parameters = fields,
                                                     .resources = resources})
                          .value();
    rd::material_instance a(definition), b(definition);
    auto view = [&](device& device, texture_usage usage) {
      auto image = resolve(device.request_texture({4, 4, 1, 1, {}, usage}));
      return resolve(device.request_texture_view(image.ref()));
    };
    auto texture = view(d, texture_usage::sampled);
    auto invalid = view(d, texture_usage::render_attachment);
    auto filter = resolve(d.request_sampler());
    auto foreign = resolve(peer.request_sampler());
    rd::material_resources inputs[] = {{image_id, texture.ref()}, {sampler_id, filter.ref()}};
    rd::material_resources mixed[] = {{image_id, texture.ref()}, {sampler_id, foreign.ref()}};
    rd::material_resources unavailable[] = {{image_id, invalid.ref()}};
    rd::parameter_edit values[] = {{tint_id, caors::vec4{0, 0, 1, 1}}};
    auto revision = a.revision();
    CHECK(a.edit(d, mixed, values).error() == rd::material_issue::invalid_resource);
    CHECK(a.edit(d, unavailable).failed());
    rd::material_resources duplicate[] = {inputs[0], inputs[0]};
    rd::parameter_edit repeated[] = {values[0], values[0]};
    rd::parameter_edit wrong_type[] = {{tint_id, 1.0f}};
    CHECK(a.edit(d, duplicate).failed());
    CHECK(a.edit(d, inputs, repeated).failed());
    CHECK(a.edit(d, inputs, wrong_type).failed());
    CHECK_FALSE(a.has_override(tint_id).value());
    CHECK(a.revision() == revision);
    REQUIRE(a.edit(d, inputs, values).ok());
    REQUIRE(b.edit(d, inputs).ok());
    CHECK(a.revision() == revision + 1);
    REQUIRE(a.has_override(tint_id).value());
    REQUIRE(a.prepare(d).ok());
    auto pending = a.prepare(d).value();
    rd::parameter_id clear_image[]{image_id}, duplicate_clear[]{image_id, image_id};
    rd::parameter_edit reset_value[] = {{tint_id, std::nullopt}};
    CHECK(a.edit(d, {}, reset_value, duplicate_clear).failed());
    CHECK(a.edit(d, {inputs, 1}, reset_value, clear_image).failed());
    CHECK(a.edit(d, {mixed + 1, 1}, reset_value, clear_image).failed());
    CHECK(a.has_override(image_id).value());
    CHECK(a.has_override(tint_id).value());
    REQUIRE(a.edit(d, inputs, values).ok());
    REQUIRE(a.edit(d, {inputs + 1, 1}).ok());
    REQUIRE(a.revision() == revision + 1);
    REQUIRE(a.edit(values).ok());
    REQUIRE(a.edit(d, {}, values).ok());
    REQUIRE(a.set(tint_id, caors::vec4{0, 0, 1, 1}).ok());
    CHECK(a.edit(repeated).failed());
    CHECK(a.edit(wrong_type).failed());
    rd::parameter_edit clear[] = {{tint_id, std::nullopt}};
    CHECK(a.edit(d, mixed, clear).failed());
    CHECK(a.has_override(tint_id).value());
    CHECK(a.revision() == revision + 1);
    CHECK(a.prepare(d, inputs).failed());
    CHECK(a.prepare(peer).error() == rd::material_issue::device_mismatch);
    CHECK(pending.poll(d).ok());
    texture.reset();
    filter.reset();
    CHECK_FALSE(d.contains(std::get<texture_view_ref>(inputs[0].resource)));
    CHECK_FALSE(d.contains(std::get<sampler_ref>(inputs[1].resource)));
    CHECK(a.edit(d, inputs).failed());
    CHECK(b.edit(d, inputs).failed());
    CHECK(a.revision() == revision + 1);
    CHECK(pending.poll(d).ok());
    CHECK(a.clear_resource(caors::guid::from_bytes({0})).failed());
    auto replacement = resolve(d.request_sampler());
    rd::material_resources replace_filter[] = {{sampler_id, replacement.ref()}};
    REQUIRE(a.edit(d, replace_filter, clear, clear_image).ok());
    CHECK(a.revision() == revision + 2);
    CHECK(a.has_override(sampler_id).value());
    CHECK_FALSE(a.has_override(image_id).value());
    CHECK_FALSE(a.has_override(tint_id).value());
    REQUIRE(a.edit(d, {}, clear, clear_image).ok());
    CHECK(a.revision() == revision + 2);
    CHECK(pending.poll(d).error() == rd::material_issue::stale);
    CHECK(a.prepare(d).failed());
    CHECK(a.edit(peer, {mixed + 1, 1}).error() == rd::material_issue::device_mismatch);
    REQUIRE(a.clear_resource(sampler_id).ok());
    REQUIRE(a.edit(peer, {mixed + 1, 1}).ok());
    auto peer_view = view(peer, texture_usage::sampled);
    rd::material_resources temporary[] = {{image_id, peer_view.ref()}};
    REQUIRE(a.prepare(peer, temporary).ok());
    // 模拟新布局，图像参数换到两个新槽。原 View 与 Sampler 的公开 Ref 均已失效。
    shader_binding moved[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16},
                              {0, 3, binding_kind::sampler, shader_stage::fragment},
                              {0, 4, binding_kind::texture, shader_stage::fragment},
                              {0, 5, binding_kind::texture, shader_stage::fragment}};
    entries[0].bindings = moved;
    code[0].reflection = shader_reflection::create(entries).value();
    auto library = shader_library::load(code).value();
    rd::resource_parameter_desc mapped[] = {{sampler_id, "new_filter", binding_kind::sampler, {3}},
                                            {image_id, "new_image", binding_kind::texture, {4, 5}}};
    auto build = [&] {
      return rd::material_template::create({.family = "a",
                                            .library = library,
                                            .shader = "sample",
                                            .entry = "main",
                                            .binding = 0,
                                            .parameters = fields,
                                            .resources = mapped});
    };
    auto compatible = build().value().with_program("extra", definition).value();
    mapped[0].id = image_id;
    mapped[1].id = caors::guid::from_bytes({1, 47});
    auto incompatible = build().value();
    CHECK(definition.with_program("bad", incompatible).failed());
    auto original = b.revision();
    auto candidate = b.prepare(d).value();
    auto rejected = b.migrate(incompatible).value();
    CHECK_FALSE(rejected.applied);
    CHECK(rejected.incompatible == caors::vector<rd::parameter_id>{image_id});
    CHECK(rejected.removed == caors::vector<rd::parameter_id>{sampler_id});
    CHECK(b.revision() == original);
    CHECK(candidate.poll(d).ok());
    auto kept = b.migrate(compatible).value();
    REQUIRE(kept.applied);
    CHECK(kept.retained == caors::vector<rd::parameter_id>{image_id, sampler_id});
    CHECK(b.revision() == original + 1);
    CHECK(candidate.poll(d).error() == rd::material_issue::stale);
    CHECK(b.has_override(image_id).value());
    auto next = b.prepare(d).value();
    auto submitted = task->submits;
    for (int i = 0; i < 8; ++i) {
      root.poll();
      auto ready = next.poll(d);
      REQUIRE(ready.ok());
      if (ready.value())
        break;
      // 仅在新提交产生时访问命令。下次推进可能已退休上一条命令。
      if (task->submits > submitted) {
        impl::latest_commands->safe = true;
        submitted = task->submits;
      }
    }
    REQUIRE(b.publish(d, std::move(next)).ok());
    auto snapshot = b.current(d).value();
    auto extra = snapshot.program("extra").value();
    CHECK(extra.revision() == snapshot.revision());
    CHECK(extra.group() != snapshot.group());
    CHECK(snapshot.program("unknown").failed());
    CHECK(extra.program("extra").failed());

    // 主入口已完成，附加入口的上传仍在途。此时不能只发布主入口。
    auto partial = b.prepare(d).value();
    auto before = task->submits;
    for (int i = 0; i < 12 && task->submits < before + 2; ++i) {
      root.poll();
      REQUIRE_FALSE(partial.poll(d).value());
      if (task->submits == before + 1 && submitted == before) {
        impl::latest_commands->safe = true;
        submitted = task->submits;
      }
    }
    REQUIRE(task->submits == before + 2);
    CHECK(b.publish(d, std::move(partial)).error() == rd::material_issue::not_ready);
    CHECK_FALSE(b.try_publish(d, partial));
    CHECK(b.current(d).value().group() == snapshot.group());
    REQUIRE(b.set(tint_id, caors::vec4{0, 0, 1, 1}).ok());
    impl::latest_commands->safe = true;
    root.poll();
    CHECK(b.try_publish(d, partial)->error() == rd::material_issue::stale);
    CHECK(partial.poll(d).error() == rd::material_issue::stale);
    CHECK(b.current(d).value().program("extra").value().group() == extra.group());
    REQUIRE(b.migrate(incompatible, rd::migration_policy::drop_incompatible).value().applied);
    CHECK_FALSE(b.has_override(image_id).value());
    CHECK(b.current(d).value().group() == snapshot.group());
    CHECK(b.current(d).value().program("extra").value().group() == extra.group());
    rd::material_resources peer_input[] = {{caors::guid::from_bytes({1, 47}), peer_view.ref()}};
    REQUIRE(b.edit(peer, peer_input).ok());
    REQUIRE(b.clear_resource(caors::guid::from_bytes({1, 47})).ok());
    REQUIRE(b.migrate(compatible).value().applied);
    REQUIRE(b.clear_resource(sampler_id).ok());
    REQUIRE(b.clear_resource(image_id).ok());
    auto last = b.revision();
    CHECK(b.clear_resource(image_id).ok());
    CHECK(b.revision() == last);
    CHECK(a.migrate(definition).value().applied);
    REQUIRE(a.edit(peer, temporary, values).ok());
    auto old_candidate = a.prepare(peer).value();
    auto before_detach = a.revision();
    a.detach_device();
    a.detach_device();
    CHECK(a.revision() == before_detach);
    CHECK(a.has_override(tint_id).value());
    CHECK(a.pending_resources().size() == 2);
    CHECK(a.publish(peer, std::move(old_candidate)).error() == rd::material_issue::stale);
    CHECK(a.edit(d, mixed).failed());
    CHECK(a.pending_resources().size() == 2);
    CHECK(a.edit(peer, temporary).failed());
    CHECK(a.prepare(peer).failed());
    CHECK(a.revision() == before_detach);
    CHECK(a.pending_resources().size() == 2);
    rd::material_resources restored[] = {temporary[0], mixed[1]};
    REQUIRE(a.edit(peer, restored).ok());
    CHECK(a.edit(d, inputs).error() == rd::material_issue::device_mismatch);
    REQUIRE(a.prepare(peer).ok());
    CHECK(a.pending_resources().empty());
    survivor.emplace(std::move(a));
  }
  root.request_close();
  for (int i = 0; i < 12; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  REQUIRE(survivor->clear_resource(sampler_id).ok());
}

TEST_CASE("材质失败和迟到候选不撤回有效快照，设备预算按实际绑定寿命归还", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  device_desc options{};
  options.budget.resources = 32;
  auto opening = root.request_device(options);
  latest->ready = latest->quiet = true;
  root.poll();
  auto d = std::move(*opening.try_take()).value();
  {
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16}};
    shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
    reflected_entry entries[] = {{"main", shader_stage::fragment, bindings, members}};
    shader_artifact code[] = {{"sample",
                               portable::artifact("sample", granit::gpu::shader_format::spirv).code,
                               shader_reflection::create(entries).value()}};
    rd::parameter_desc fields[] = {
        {caors::guid::from_bytes({1}), "color", "tint", caors::vec4{1, 0, 0, 1}}};
    auto definition = rd::material_template::create({.family = "a",
                                                     .library = shader_library::load(code).value(),
                                                     .shader = "sample",
                                                     .entry = "main",
                                                     .binding = 0,
                                                     .parameters = fields})
                          .value();
    rd::material_instance instance(definition), other(definition);
    auto prepare = [&] {
      auto candidate = instance.prepare(d).value();
      auto previous = latest->submits;
      for (int i = 0; i < 8 && latest->submits == previous; ++i) {
        root.poll();
        REQUIRE_FALSE(candidate.poll(d).value());
      }
      REQUIRE(latest->submits == previous + 1);
      impl::latest_commands->safe = true;
      root.poll();
      REQUIRE(candidate.poll(d).value());
      return candidate;
    };
    REQUIRE(instance.set(caors::guid::from_bytes({1}), caors::vec4{1, 0, 0, 1}).ok());
    {
      auto stale = prepare();
      REQUIRE(instance.clear_override(caors::guid::from_bytes({1})).ok());
      CHECK(instance.publish(d, std::move(stale)).error() == rd::material_issue::stale);
    }
    root.poll();
    auto first = prepare();
    REQUIRE(instance.clear_override(caors::guid::from_bytes({1})).ok());
    CHECK(other.try_publish(d, first)->error() == rd::material_issue::stale);
    CHECK(other.publish(d, std::move(first)).error() == rd::material_issue::stale);
    REQUIRE(instance.publish(d, std::move(first)).ok());
    auto original = instance.current(d).value().group();
    auto late = prepare();
    CHECK(instance.set(caors::guid::from_bytes({1}), caors::vec4{0, 0, 1, 1}).ok());
    auto blocked = instance.prepare(d).value();
    root.poll();
    CHECK(instance.try_publish(d, blocked)->error() == rd::material_issue::allocation_failed);
    CHECK(instance.try_publish(d, blocked)->error() == rd::material_issue::stale);
    CHECK(instance.try_publish(d, late)->error() == rd::material_issue::stale);
    CHECK(instance.current(d).value().group() == original);
    CHECK(instance.publish(d, std::move(late)).error() == rd::material_issue::stale);
    CHECK(late.poll(d).error() == rd::material_issue::stale);
    root.poll();
    auto next = prepare();
    auto moved = std::move(instance);
    CHECK(instance.try_publish(d, next)->error() == rd::material_issue::stale);
    REQUIRE(moved.try_publish(d, next)->ok());
    instance = std::move(moved);
    CHECK_FALSE(d.contains(original));
    CHECK(instance.current(d).value().revision() == instance.revision());
    auto published = instance.revision();
    REQUIRE(instance.clear_override(caors::guid::from_bytes({1})).ok());
    CHECK(instance.current(d).value().revision() == published);
  }
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("异步上传后释放网格，命令保留共享缓冲直到安全退休", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto request =
      d.request_buffer({80, buffer_usage::vertex | buffer_usage::index | buffer_usage::copy_dst});
  CHECK_FALSE(request.try_take());
  root.poll();
  auto owner = std::move(*request.try_take()).value();
  auto id = owner.ref();
  {
    auto data = rd::geometry_buffer::adopt(d, std::move(owner)).value();
    auto batch = d.create_upload_batch().value();
    std::array<std::byte, 72> vertices{};
    REQUIRE(batch.upload_buffer(id, 0, vertices).ok());
    // 三个 16 位索引只占 6 字节。补齐传输长度，不扩大索引范围。
    std::uint16_t padded[] = {0, 1, 2, 0};
    auto bytes = std::as_bytes(std::span(padded));
    CHECK(batch.upload_buffer(id, 72, bytes.first(6)).failed());
    REQUIRE(batch.upload_buffer(id, 72, bytes).ok());
    rd::vertex_stream streams[] = {{data, 0, 24}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                    {1, 0, 12, rd::vertex_format::float3}};
    auto geo = rd::geometry::create(d, 3, streams, attrs,
                                    rd::index_stream{data, 72, 3, rd::index_format::uint16})
                   .value();
    REQUIRE(rd::check_forward_layout(geo) == rd::forward_layout_issue::none);
    auto model = rd::mesh::create(d, geo).value();
    CHECK(model.primitives().front().count == 3);
    auto cmd = std::move(batch).finish().value();
    REQUIRE(d.default_queue().submit(cmd).accepted());
  }
  CHECK_FALSE(d.contains(id));
  CHECK(d.memory_usage().value().resources.in_flight == 80);
  impl::latest_commands->safe = true;
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("几何共享范围并核对布局、索引及材质槽", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto peer = open_ready(root);
  auto request = d.request_buffer({64, buffer_usage::index | buffer_usage::vertex});
  auto wrong = d.request_buffer({64, buffer_usage::storage});
  root.poll();
  auto rejected = std::move(*wrong.try_take()).value();
  CHECK(rd::geometry_buffer::adopt(d, std::move(rejected)).failed());
  CHECK(!rejected.empty());
  auto owner = std::move(*request.try_take()).value();
  auto id = owner.ref();
  rd::mesh model;
  {
    auto data = rd::geometry_buffer::adopt(d, std::move(owner)).value();
    rd::vertex_stream streams[] = {{data, 0, 16}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                    {1, 0, 12, rd::vertex_format::unorm8x4}};
    auto make = [&] { return rd::geometry::create(d, 3, streams, attrs); };
    auto triangles = make().value();
    CHECK(rd::check_forward_layout(triangles) == rd::forward_layout_issue::invalid_normal);
    rd::vertex_stream interleaved[] = {{data, 0, 24}};
    rd::vertex_attribute fields[] = {{0, 0, 0, rd::vertex_format::float3},
                                     {1, 0, 12, rd::vertex_format::float3}};
    auto drawable = rd::geometry::create(d, 2, interleaved, fields).value();
    CHECK(rd::check_forward_layout(drawable) == rd::forward_layout_issue::none);
    CHECK_FALSE(drawable.valid_for(peer));
    attrs[1].location = 0;
    CHECK(make().failed());
    attrs[1].location = 1;
    attrs[1].stream = 1;
    CHECK(make().failed());
    attrs[1].stream = 0;
    attrs[1].offset = 16;
    CHECK(make().failed());
    attrs[1].offset = 12;
    streams[0].offset = UINT64_MAX - 3;
    CHECK(make().failed());
    streams[0].offset = 0;
    streams[0].stride = 0;
    CHECK(make().failed());
    streams[0].stride = 16;
    CHECK(rd::geometry::create(peer, 3, streams, attrs).failed());
    CHECK(rd::geometry::create(d, UINT32_MAX, streams, attrs).failed());
    rd::index_stream index{data, 48, 4, rd::index_format::uint32};
    auto indexed = rd::geometry::create(d, 3, streams, attrs, index).value();
    auto narrowed = indexed.select_attributes(d, std::span(attrs).first(1)).value();
    CHECK(narrowed.required_joints() == 0);
    CHECK(narrowed.indices()->buffer.ref() == id);
    CHECK(narrowed.attributes().size() == 1);
    auto single = rd::mesh::create(d, indexed).value();
    REQUIRE(single.primitives().size() == 1);
    CHECK(single.material_slots() == 1);
    CHECK(single.primitives()[0].material_slot == 0);
    CHECK(single.primitives()[0].first == 0);
    CHECK(single.primitives()[0].count == 4);
    CHECK(rd::mesh::create(d, triangles).value().primitives()[0].count == 3);
    CHECK(rd::mesh::create(peer, indexed).failed());
    CHECK(rd::mesh::create(d, {}).failed());
    index.count = 5;
    CHECK(rd::geometry::create(d, 3, streams, attrs, index).failed());
    index.count = 3;
    index.offset = 49;
    CHECK(rd::geometry::create(d, 3, streams, attrs, index).failed());
    rd::primitive parts[] = {{triangles, 0, 3, 0}, {indexed, 1, 3, 1}};
    model = rd::mesh::create(d, parts, 2).value();
    parts[0].first = 1;
    CHECK(rd::mesh::create(d, parts, 2).failed());
    parts[0].first = 0;
    parts[1].count = UINT32_MAX;
    CHECK(rd::mesh::create(d, parts, 2).failed());
    CHECK(rd::mesh::create(d, {}, 2).failed());
  }
  CHECK(d.contains(id));
  CHECK(model.primitives()[0].source.attributes()[1].offset == 12);
  CHECK(model.primitives()[1].source.indices()->count == 4);
  auto copy = model;
  model = {};
  CHECK(d.contains(id));
  copy = {};
  CHECK(!d.contains(id));
  rejected.reset();
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
