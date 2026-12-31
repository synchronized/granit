// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
namespace ui = granit::integration::imgui;
class imgui_case {
  static constexpr auto format = gpu::texture_format::rgba8_unorm;
  std::optional<ui::renderer> renderer_;
  ImTextureData tex_;
  ImTextureFormat input_;
  ImVector<ImTextureData*> textures_;
  std::optional<rd::canvas_layer> layers_[2];
  std::optional<rg::execution> execution_;
  std::optional<gpu::readback> result_;
  std::optional<gpu::completion_point> point_;
  int step_{};
  bool started_{};

  gpu::texture business_;
  gpu::texture_view view_;
  gpu::sampler sampler_;
  std::optional<gpu::texture_request> texture_request_;
  std::optional<gpu::texture_view_request> view_request_;
  std::optional<gpu::sampler_request> sampler_request_;

  bool prepare_business(gpu::device& d) {
    if (!texture_request_) {
      texture_request_ = d.request_texture(
          {1, 1, 1, 1, format, gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
      sampler_request_ = d.request_sampler();
    }
    if (business_.empty()) {
      auto ready = texture_request_->try_take();
      if (!ready)
        return false;
      business_ = std::move(*ready).value();
      view_request_ = d.request_texture_view(business_.ref(), {0, 1, 0, 1});
      auto batch = d.create_upload_batch().value();
      std::byte white[4] = {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
      CHECK_STEP(batch.upload_texture(business_.ref(), {0, 0, 0, 0, 1, 1}, {}, white).ok());
      auto cmd = std::move(batch).finish().value();
      CHECK_STEP(d.default_queue().submit(cmd).status == gpu::submit_status::accepted);
    }
    if (view_.empty()) {
      auto ready = view_request_->try_take();
      if (!ready)
        return false;
      view_ = std::move(*ready).value();
    }
    if (sampler_.empty()) {
      auto ready = sampler_request_->try_take();
      if (!ready)
        return false;
      sampler_ = std::move(*ready).value();
    }
    return true;
  }

  void capture() {
    if (step_ == 0) {
      ImGui::CreateContext();
      auto& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.DisplaySize = {200, 100};
      io.BackendFlags |=
          ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
      ImGui::NewFrame();
      ImGui::GetBackgroundDrawList()->AddText({1, 1}, IM_COL32_WHITE, "Granit");
      ImGui::Render();
      auto& data = *ImGui::GetDrawData();
      CHECK_STEP(data.Textures && data.Textures->Size > 0 && data.TotalIdxCount > 0);
      CHECK_STEP(renderer_->capture(data).ok());
      return;
    }
    ImDrawData data;
    data.Valid = true;
    data.DisplayPos = {10, 20};
    data.DisplaySize = {8, 8};
    data.FramebufferScale = {2, 2};
    data.Textures = &textures_;
    if (step_ == 1) {
      tex_.Create(input_, 2, 1);
      std::fill_n(tex_.Pixels, 2 * tex_.BytesPerPixel, 255);
      tex_.Pixels[tex_.BytesPerPixel - 1] = 128;
      tex_.Pixels[2 * tex_.BytesPerPixel - 1] = 0;
      textures_.push_back(&tex_);
    } else if (step_ == 2) {
      tex_.Pixels[2 * tex_.BytesPerPixel - 1] = 255;
      tex_.Updates.push_back({1, 0, 1, 1});
      tex_.SetStatus(ImTextureStatus_WantUpdates);
    } else {
      tex_.WantDestroyNextFrame = true;
      tex_.SetStatus(ImTextureStatus_WantDestroy);
      CHECK_STEP(renderer_->capture(data).ok());
      return;
    }
    // 三组偏移各自引用一个四边形。提交前销毁列表，验证同步复制。
    ImDrawList list(nullptr);
    data.CmdLists.push_back(&list);
    list.VtxBuffer.push_back({});
    list.IdxBuffer.push_back(123);
    for (int pass = 0; pass < 3; ++pass) {
      ImDrawCmd cmd;
      cmd.TexRef = tex_.GetTexRef();
      cmd.ClipRect = pass ? ImVec4{13, 20, 14, 28} : ImVec4{11, 20, 14, 28};
      if (pass == 2) {
        cmd.TexRef = ImTextureRef(ImTextureID(42));
        cmd.ClipRect = {15, 20, 16, 28};
      }
      cmd.VtxOffset = list.VtxBuffer.Size;
      cmd.IdxOffset = list.IdxBuffer.Size;
      cmd.ElemCount = 6;
      list.CmdBuffer.push_back(cmd);
      for (auto p : {ImVec2{10, 20}, ImVec2{18, 20}, ImVec2{18, 28}, ImVec2{10, 28}})
        list.VtxBuffer.push_back({p,
                                  {pass ? 0.25f : 0.75f, 0.5f},
                                  pass ? IM_COL32(0, 255, 0, 255) : IM_COL32(128, 0, 0, 255)});
      for (int i : {0, 1, 2, 0, 2, 3})
        list.IdxBuffer.push_back(static_cast<ImDrawIdx>(i));
    }
    bool resolved = false;
    CHECK_STEP(renderer_
                   ->capture(data,
                             [&](ImTextureID id) {
                               CHECK_STEP(id == ImTextureID(42));
                               resolved = true;
                               return ui::image_binding{view_.ref(), sampler_.ref()};
                             })
                   .ok());
    CHECK_STEP(resolved);
    // 在设备读取快照前改写原图，两个版本仍应分别显示捕获时的透明度。
    tex_.Pixels[2 * tex_.BytesPerPixel - 1] ^= 255;
  }

public:
  explicit imgui_case(ImTextureFormat input) : input_(input) {}
  bool advance(gpu::device& d, gpu::device& other) {
    if (step_ == 6)
      return true;
    if (step_ < 4) {
      if (step_ == 1 && !prepare_business(d))
        return false;
      if (!renderer_) {
        if (input_ == ImTextureFormat_RGBA32)
          renderer_.emplace(unlit_test::library(), format,
                            ui::renderer_options{.uploads = gpu::upload_policy::queued});
        else
          renderer_.emplace(unlit_test::library(), format);
      }
      if (!started_) {
        capture();
        started_ = true;
      }
      auto r = renderer_->advance(d);
      CHECK_STEP(r.ok());
      if (!r.value())
        return false;
      CHECK_STEP(renderer_->advance(other).error() == ui::issue::device_mismatch);
      auto* table = step_ == 0 ? ImGui::GetDrawData()->Textures : &textures_;
      if (step_ == 1) {
        ++tex_.UniqueID;
        CHECK_STEP(renderer_->publish(table).error() == ui::issue::texture_conflict);
        CHECK_STEP(tex_.TexID == ImTextureID_Invalid && tex_.Status == ImTextureStatus_WantCreate);
        --tex_.UniqueID;
      }
      CHECK_STEP(renderer_->publish(table).ok());
      auto layer = renderer_->take();
      CHECK_STEP(layer.ok() && renderer_->take().failed());
      if (step_ == 0) {
        CHECK_STEP((*table)[0]->Status == ImTextureStatus_OK);
        CHECK_STEP(renderer_->detach(table).ok());
        renderer_.reset();
        auto& io = ImGui::GetIO();
        io.BackendFlags &=
            ~(ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset);
        ImGui::DestroyContext();
      } else if (step_ <= 2) {
        CHECK_STEP(tex_.Status == ImTextureStatus_OK && tex_.TexID != ImTextureID_Invalid);
        layers_[step_ - 1] = std::move(layer).value();
      } else {
        CHECK_STEP(d.contains(view_.ref()) && d.contains(sampler_.ref()));
        view_.reset();
        sampler_.reset();
        business_.reset();
        CHECK_STEP(tex_.Status == ImTextureStatus_Destroyed && tex_.TexID == ImTextureID_Invalid);
        CHECK_STEP(renderer_->detach(table).ok());
        renderer_.reset();
      }
      started_ = false;
      ++step_;
      return false;
    }
    // 销毁适配器后重放更新前后两个版本，检查混合顺序和物理裁剪。
    if (result_) {
      CHECK_STEP(point_);
      auto retired = d.default_queue().reached(*point_);
      CHECK_STEP(retired.ok());
      if (!retired.value())
        return false;
      auto done = result_->status();
      if (!done)
        return false;
      CHECK_STEP(done->ok());
      auto bytes = done->value().bytes.view();
      CHECK_STEP(bytes.size() == 16 * 16 * 4);
      auto pixel = [&](unsigned x, int red, int green, int alpha) {
        int expected[] = {red, green, 0, alpha};
        for (unsigned i = 0; i < 4; ++i)
          CHECK_STEP(std::abs(std::to_integer<int>(bytes[(4 * 16 + x) * 4 + i]) - expected[i]) <=
                     1);
      };
      pixel(1, 0, 0, 0);
      pixel(3, step_ == 4 ? 0 : 55, 0, step_ == 4 ? 0 : 255);
      pixel(6, step_ == 4 ? 0 : 27, 128, step_ == 4 ? 128 : 255);
      pixel(8, 0, 0, 0);
      pixel(10, 0, 255, 255);
      result_.reset();
      if (++step_ == 6)
        std::puts("imgui-pixels-ok");
      return step_ == 6;
    }
    if (!execution_) {
      auto layer = *layers_[step_ - 4];
      rd::pipeline_definition recipe;
      recipe.add(rd::requirement::required, [layer](const auto&) { return layer; });
      recipe.add_texture_readback("readback", layer.color());
      auto runtime = recipe.instantiate(d).value();
      auto built = runtime.build(d, rd::frame{1, 1, 1, 16, 16, format});
      CHECK_STEP(built.ok());
      execution_.emplace(std::move(built.value().plan));
      CHECK_STEP(execution_->begin(d).ok());
      layers_[step_ - 4].reset();
    }
    auto ready = execution_->poll(d);
    CHECK_STEP(ready.ok());
    if (!ready.value())
      return false;
    auto sent = execution_->submit(d).value();
    CHECK_STEP(sent.status == gpu::submit_status::accepted && sent.download && sent.observer);
    point_ = sent.observer->point();
    result_ = sent.download;
    execution_.reset();
    return false;
  }
};
