// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/texture_upload.h>
#include <granit/integrations/caors/compound_async.h>

namespace granit::gpu {
/** 在设备执行器上移交纹理上传，宿主仍须推进实例。 */
inline auto caors_as_task(caors::scope& owner, texture_upload_request request) {
  return detail::compound_async::run<texture, caors::error>(owner, std::move(request));
}
} // namespace granit::gpu
