// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../gpu/device_borrow.h"
#include "../../shared/vector_checks.h"
#include "uniform.h"
#include <algorithm>
#include <bit>
#include <caors/containers/vector.h>
#include <caors/math/vector.h>
#include <cmath>
#include <granit/standard/environment/environment.h>
#include <numbers>

namespace granit::rendering {
namespace {
using vec = caors::math::vec3_t<double>;
using u = std::uint32_t;
constexpr double pi = std::numbers::pi;
constexpr u header = 8, lut = 32;
constexpr std::byte magic[] = {std::byte{'G'}, std::byte{'I'}, std::byte{'B'}, std::byte{1}};
bool valid(u n) { return n >= 2 && n <= 1024 && std::has_single_bit(n); }
u width(u n) { return std::max(n * 6, lut); }
u height(u n) { return 2 * n + std::min(n, 16u) + lut; }
u length_of(u n) { return header + 4 * width(n) * height(n); }
u byte(std::byte b) { return std::to_integer<u>(b); }
u edge_of(std::span<const std::byte> data) { return byte(data[4]) + 256 * byte(data[5]); }
vec direction(u face, double x, double y) {
  vec rays[] = {{1, -y, -x}, {-1, -y, x}, {x, 1, y}, {x, -1, -y}, {x, -y, 1}, {-x, -y, -1}};
  return caors::math::normalized(rays[face]);
}
vec sample(std::span<const caors::vec3> faces, u n, vec d) {
  auto a = std::abs(d.x), b = std::abs(d.y), c = std::abs(d.z);
  double x, y;
  u f;
  if (a >= b && a >= c) {
    f = d.x > 0 ? 0 : 1;
    x = (f ? d.z : -d.z) / a;
    y = -d.y / a;
  } else if (b >= c) {
    f = d.y > 0 ? 2 : 3;
    x = d.x / b;
    y = (f == 2 ? d.z : -d.z) / b;
  } else {
    f = d.z > 0 ? 4 : 5;
    x = (f == 4 ? d.x : -d.x) / c;
    y = -d.y / c;
  }
  auto index = [n](double v) { return std::min(n - 1, u(std::max(0., (v + 1) * 0.5 * n))); };
  auto& p = faces[(f * n + index(y)) * n + index(x)];
  return {p[0], p[1], p[2]};
}
// 按纹素角点求精确立体角，避免角落与面中心权重相同。
double area(double x, double y) { return std::atan2(x * y, std::sqrt(x * x + y * y + 1)); }
double average(std::span<const caors::vec3> faces, u n) {
  double total = 0, dx = 2. / n;
  for (u i = 0; i < faces.size(); ++i) {
    auto& p = faces[i];
    if (!detail::finite_components(p, 0.f))
      return 0;
    double x = (i % n) * dx - 1, y = (i / n % n) * dx - 1;
    double omega = area(x + dx, y + dx) - area(x + dx, y) - area(x, y + dx) + area(x, y);
    total += omega * (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]);
  }
  return total * 0.25;
}
std::byte quant(double a) { return std::byte(u(std::round(std::clamp(a, 0., 1.) * 255))); }
void encode(std::byte* dst, vec v) {
  double peak = std::max({v.x, v.y, v.z});
  if (peak < 0x1p-126)
    return;
  int exponent{};
  std::frexp(peak, &exponent);
  auto scale = std::ldexp(1., -exponent);
  dst[0] = quant(v.x * scale);
  dst[1] = quant(v.y * scale);
  dst[2] = quant(v.z * scale);
  dst[3] = std::byte(exponent + 128);
}
// Hammersley 低差异序列。漫反射按余弦抽样，镜面按 GGX 半程向量抽样。
caors::vector<vec> kernel(u count, double rough, bool diffuse) {
  caors::vector<vec> result;
  result.reserve(count);
  double a2 = std::pow(rough, 4);
  for (u i = 0; i < count; ++i) {
    double t = 0, weight = 0.5;
    for (u k = i; k; k >>= 1, weight *= 0.5)
      t += weight * (k & 1u);
    double phi = 2 * pi * i / count;
    double z = diffuse ? std::sqrt(1 - t) : std::sqrt((1 - t) / (1 + (a2 - 1) * t));
    double r = std::sqrt(std::max(0., 1 - z * z));
    result.push_back({r * std::cos(phi), r * std::sin(phi), z});
  }
  return result;
}
vec integrate(vec normal, std::span<const vec> taps, std::span<const caors::vec3> faces, u n,
              bool diffuse) {
  auto tangent = caors::math::normalized(
      cross(std::abs(normal.z) < 0.99 ? vec{0, 0, 1} : vec{1, 0, 0}, normal));
  auto bitangent = cross(normal, tangent);
  vec sum{};
  double weight = 0;
  for (auto h : taps) {
    auto l = tangent * h.x + bitangent * h.y + normal * h.z;
    if (!diffuse)
      l = l * (2 * h.z) - normal;
    auto w = diffuse ? 1. : std::max(0., 2 * h.z * h.z - 1.);
    if (w > 0) {
      sum += sample(faces, n, l) * w;
      weight += w;
    }
  }
  return sum / weight;
}
void brdf(std::byte* dst, u count) {
  for (u y = 0; y < lut; ++y) {
    double rough = (y + .5) / lut, a2 = std::pow(rough, 4);
    auto taps = kernel(count, rough, false);
    for (u x = 0; x < lut; ++x) {
      double nv = (x + .5) / lut, s = 0, b = 0;
      for (auto h : taps) {
        double vh = std::sqrt(1 - nv * nv) * h.x + nv * h.z, nl = 2 * vh * h.z - nv;
        if (nl <= 0)
          continue;
        auto g = 2 * nl * vh /
                 (h.z * (nl * std::sqrt(nv * nv * (1 - a2) + a2) +
                         nv * std::sqrt(nl * nl * (1 - a2) + a2)));
        auto f = std::pow(1 - vh, 5);
        s += g * (1 - f);
        b += g * f;
      }
      dst[4 * x] = quant(s / count);
      dst[4 * x + 1] = quant(b / count);
    }
    dst += 4 * lut;
  }
}
}
std::array<caors::vec3, 6> detail::ambient_axes(const environment_asset& asset) noexcept {
  std::array<caors::vec3, 6> result{};
  const auto bytes = asset.bytes();
  if (bytes.empty())
    return result;
  const auto n = edge_of(bytes);
  const auto edge = std::min(16u, n);
  // 漫反射层为偶数边长，轴向正好落在每面中心四个纹素之间。先解码再平均。
  for (u face = 0; face < 6; ++face) {
    caors::vec3 color{0.f};
    for (u y = edge / 2 - 1; y <= edge / 2; ++y)
      for (u x = edge / 2 - 1; x <= edge / 2; ++x) {
        auto i = header + 4 * ((2 * n + y) * width(n) + face * edge + x);
        float scale = std::ldexp(0.25f / 255.f, int(byte(bytes[i + 3])) - 128);
        color += caors::vec3{float(byte(bytes[i])), float(byte(bytes[i + 1])),
                             float(byte(bytes[i + 2]))} *
                 scale;
      }
    result[face] = color;
  }
  return result;
}

bool detail::uniform_environment(const environment_asset& asset) noexcept {
  const auto bytes = asset.bytes();
  if (bytes.empty())
    return false;
  const auto n = edge_of(bytes);
  const auto pixels = bytes.subspan(header);
  // 只比较六个面真正占用的行段，跳过行尾填充、层间空行和 BRDF 查找表。
  const auto uniform_level = [&](u edge, u top) {
    for (u y = 0; y < edge; ++y) {
      auto row = pixels.subspan(4 * (top + y) * width(n), 4 * 6 * edge);
      if (!std::ranges::equal(row.first(4), pixels.first(4)) ||
          !std::ranges::equal(row.first(row.size() - 4), row.subspan(4)))
        return false;
    }
    return true;
  };
  for (u edge = n; edge; edge >>= 1)
    if (!uniform_level(edge, 2 * (n - edge)))
      return false;
  return uniform_level(std::min(16u, n), 2 * n);
}

environment_result<environment_asset>
environment_asset::bake(u n, std::span<const caors::vec3> faces, u count) {
  if (!valid(n) || faces.size() != 6 * n * n || count < 16 || count > 4096)
    return caors::unexpected{environment_issue::invalid_shape};
  auto lux = average(faces, n);
  if (!(lux > 0))
    return caors::unexpected{environment_issue::invalid_radiance};
  auto bytes = std::make_shared<caors::vector<std::byte>>(length_of(n));
  auto* p = bytes->data();
  std::copy_n(magic, 4, p);
  p[4] = std::byte(n & 255);
  p[5] = std::byte(n >> 8);
  p[6] = std::byte(count & 255);
  p[7] = std::byte(count >> 8);
  auto levels = u(std::bit_width(n));
  for (u m = 0; m <= levels; ++m) {
    bool diffuse = m == levels;
    u size = diffuse ? std::min(16u, n) : n >> m;
    u top = diffuse ? 2 * n : 2 * (n - size);
    auto taps = kernel(count, double(m) / (levels - 1), diffuse);
    for (u f = 0; f < 6; ++f)
      for (u y = 0; y < size; ++y)
        for (u x = 0; x < size; ++x) {
          auto ray = direction(f, (2. * x + 1) / size - 1, (2. * y + 1) / size - 1);
          auto color = m ? integrate(ray, taps, faces, n, diffuse) : sample(faces, n, ray);
          encode(p + header + 4 * ((top + y) * width(n) + f * size + x), color / lux);
        }
  }
  caors::vector<std::byte> table(lut * lut * 4);
  brdf(table.data(), count);
  for (u y = 0; y < lut; ++y)
    std::copy_n(table.data() + 4 * y * lut, 4 * lut,
                p + header + 4 * (height(n) - lut + y) * width(n));
  return environment_asset(bytes);
}
environment_result<environment_asset> environment_asset::load(std::span<const std::byte> bytes) {
  if (bytes.size() < header || !std::equal(bytes.begin(), bytes.begin() + 4, magic))
    return caors::unexpected{environment_issue::invalid_asset};
  auto n = edge_of(bytes), count = byte(bytes[6]) + 256 * byte(bytes[7]);
  if (!valid(n) || bytes.size() != length_of(n) || count < 16 || count > 4096)
    return caors::unexpected{environment_issue::invalid_asset};
  for (std::size_t i = header + 3; i < bytes.size(); i += 4)
    if (byte(bytes[i]) > 160)
      return caors::unexpected{environment_issue::invalid_asset};
  return environment_asset(std::make_shared<caors::vector<std::byte>>(bytes.begin(), bytes.end()));
}
caors::vector<std::uint16_t> detail::linear_atlas(const environment_asset& asset) {
  if (asset.bytes().empty())
    return {};
  const auto n = edge_of(asset.bytes());
  // 限制展开后的图集不超过 7 MiB。更大或均匀的图集保留 RGBE。
  if (n > 256 || uniform_environment(asset))
    return {};
  auto pixels = asset.bytes().subspan(header);
  caors::vector<std::uint16_t> result(pixels.size());
  const auto diffuse = std::min(n, 16u);
  const auto lut_top = 2 * n + diffuse;
  auto edge = n;
  for (u y = 0; y < height(n); ++y) {
    // 每级镜面占 edge 行，末级之后的空行及右侧填充不参与范围判断。
    if (edge && y == 2 * n - edge)
      edge >>= 1;
    const u count = y >= lut_top ? lut : 6 * (y >= 2 * n ? diffuse : edge);
    for (u x = 0; x < count; ++x) {
      auto i = 4 * (y * width(n) + x);
      const int exponent = y >= lut_top ? 0 : int(byte(pixels[i + 3])) - 128;
      for (u c = 0; c < 3; ++c) {
        // 保留整数尾数，过滤后再除以 255。8 位尾数在正规半精度范围内可精确表示。
        float v = std::ldexp(float(byte(pixels[i + c])), exponent);
        if (v == 0.f)
          continue;
        if (v < 0x1p-14f || v > 65504.f)
          return {};
        result[i + c] = static_cast<std::uint16_t>((std::bit_cast<u>(v) - 0x38000000u) >> 13);
      }
    }
  }
  return result;
}

struct environment_request::state {
  caors::vector<std::uint16_t> linear;
  gpu::sampler_request sampling;
  gpu::sampler sampler;
  environment_asset asset;
  gpu::queue queue;
  gpu::texture_request request;
  gpu::texture image;
  gpu::texture_view_request view;
  std::optional<gpu::submission> sent;
  bool uploaded{};
  struct cube {
    u edge{}, levels{};
    gpu::texture_request request{};
    gpu::texture image{};
    gpu::texture_view_request view{};
    gpu::texture_view ready{};
  };
  std::array<cube, 2> cubes{};
  bool cube_requested{};
};
environment_request::environment_request(const gpu::device& d, environment_asset asset,
                                         options opts) {
  if (asset.bytes().empty())
    return;
  auto n = edge_of(asset.bytes());
  constexpr auto usage = gpu::texture_usage::sampled | gpu::texture_usage::copy_dst;
  auto caps = d.query_format(gpu::texture_format::rgba16_float);
  caors::vector<std::uint16_t> linear;
  if (!caps.failed() && caps.value().filterable &&
      (caps.value().usage | usage) == caps.value().usage)
    linear = detail::linear_atlas(asset);
  auto format =
      linear.empty() ? gpu::texture_format::rgba8_unorm : gpu::texture_format::rgba16_float;
  const bool cubes =
      opts.cube_ibl && !linear.empty() && d.binding_limits().max_bindings_per_group >= 13;
  data_ = std::make_unique<state>(
      state{std::move(linear),
            d.request_sampler({gpu::filter_mode::linear, gpu::filter_mode::linear,
                               cubes ? gpu::filter_mode::linear : gpu::filter_mode::nearest}),
            {},
            std::move(asset),
            d.default_queue(),
            d.request_texture({width(n), height(n), 1, 1, format, usage}),
            {},
            {},
            {}});
  data_->cube_requested = opts.cube_ibl;
  if (cubes) {
    auto make = [&](u edge, u levels) {
      return state::cube{edge, levels,
                         d.request_texture({edge, edge, 6, levels, format, usage, true})};
    };
    data_->cubes[0] = make(n, static_cast<u>(std::bit_width(n)));
    data_->cubes[1] = make(std::min(n, 16u), 1);
  }
}
environment_request::environment_request(environment_request&&) noexcept = default;
environment_request& environment_request::operator=(environment_request&&) noexcept = default;
environment_request::~environment_request() = default;
std::optional<caors::result<environment_map, environment_issue>>
environment_request::advance_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take(borrow.get());
}

void environment_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  auto& s = *data_;
  if (s.image.empty())
    gpu::detail::async_access::attach(s.request, attach ? &node : nullptr);
  else if (!s.uploaded && s.cubes[0].edge && s.cubes[1].ready.empty()) {
    auto& cube = s.cubes[s.cubes[0].ready.empty() ? 0 : 1];
    if (cube.image.empty())
      gpu::detail::async_access::attach(cube.request, attach ? &node : nullptr);
    else
      gpu::detail::async_access::attach(cube.view, attach ? &node : nullptr);
  } else if (s.uploaded && s.sampler.empty())
    gpu::detail::async_access::attach(s.sampling, attach ? &node : nullptr);
  else if (s.uploaded)
    gpu::detail::async_access::attach(s.view, attach ? &node : nullptr);
  else
    gpu::detail::async_access::watch_upload(s.queue, s.sent, node, attach);
}
environment_result<bool> environment_request::advance(const gpu::device& d) {
  auto& s = *data_;
  if (s.queue.check(d, gpu::queue_operation::transfer).failed())
    return caors::unexpected{environment_issue::device};
  if (s.image.empty()) {
    auto result = s.request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{environment_issue::allocation_failed};
    s.image = std::move(*result).value();
    s.view = d.request_texture_view(s.image.ref(), {0, 1, 0, 1});
  }
  for (auto& cube : s.cubes) {
    if (!cube.edge || !cube.ready.empty())
      continue;
    if (cube.image.empty()) {
      auto t = cube.request.try_take();
      if (!t)
        return false;
      if (t->failed())
        return caors::unexpected{environment_issue::allocation_failed};
      cube.image = std::move(*t).value();
      cube.view = d.request_texture_view(cube.image.ref(),
                                         {0, cube.levels, 0, 6, gpu::view_dimension::cube});
    }
    auto view = cube.view.try_take();
    if (!view)
      return false;
    if (view->failed())
      return caors::unexpected{environment_issue::device};
    cube.ready = std::move(*view).value();
  }
  if (!s.sent) {
    auto batch = d.create_upload_batch();
    auto n = edge_of(s.asset.bytes());
    if (batch.failed() || batch.value()
                              .upload_texture(s.image.ref(), {0, 0, 0, 0, width(n), height(n)}, {},
                                              s.linear.empty() ? s.asset.bytes().subspan(header)
                                                               : std::as_bytes(std::span{s.linear}))
                              .failed())
      return caors::unexpected{environment_issue::upload};
    // 直接从预过滤图集逐面上传，保留原始粗糙度层，不生成普通缩小链。
    for (std::size_t i = 0; i < s.cubes.size(); ++i) {
      auto& cube = s.cubes[i];
      for (u mip = 0; mip < cube.levels; ++mip) {
        auto m = cube.edge >> mip;
        auto row = i == 0 ? 2 * (n - m) : 2 * n;
        for (u face = 0; face < 6; ++face) {
          auto offset = (row * width(n) + face * m) * 8;
          if (batch.value()
                  .upload_texture(cube.image.ref(), {mip, face, 0, 0, m, m}, {offset, width(n) * 8},
                                  std::as_bytes(std::span{s.linear}))
                  .failed())
            return caors::unexpected{environment_issue::upload};
        }
      }
    }
    auto cmd = std::move(batch).value().finish();
    if (cmd.failed())
      return caors::unexpected{environment_issue::upload};
    auto receipt = s.queue.submit(cmd.value());
    if (receipt.retry_after_poll())
      return false;
    if (!receipt.observer || !receipt.accepted())
      return caors::unexpected{environment_issue::upload};
    s.sent = receipt.observer;
  }
  auto done = s.sent->status();
  if (!done)
    return false;
  if (done->failed())
    return caors::unexpected{environment_issue::upload};
  s.uploaded = true;
  return true;
}
std::optional<environment_result<environment_map>>
environment_request::try_take(const gpu::device& d) {
  if (!data_)
    return caors::unexpected{environment_issue::invalid_asset};
  auto result = advance(d);
  if (result.failed()) {
    data_.reset();
    return caors::unexpected{result.error()};
  }
  if (!result.value())
    return {};
  if (data_->sampler.empty()) {
    auto sampler = data_->sampling.try_take();
    if (!sampler)
      return {};
    if (sampler->failed()) {
      data_.reset();
      return caors::unexpected{environment_issue::device};
    }
    data_->sampler = std::move(*sampler).value();
  }
  auto ready = data_->view.try_take();
  if (!ready)
    return {};
  auto s = std::move(data_);
  if (ready->failed())
    return caors::unexpected{environment_issue::device};
  return environment_map({std::move(*ready).value(),
                          edge_of(s->asset.bytes()),
                          detail::uniform_environment(s->asset),
                          std::move(s->sampler),
                          !s->linear.empty(),
                          detail::ambient_axes(s->asset),
                          {std::move(s->cubes[0].ready), std::move(s->cubes[1].ready)},
                          s->cube_requested});
}
} // namespace granit::rendering
