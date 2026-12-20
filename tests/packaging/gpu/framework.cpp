// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/rendering/draw.h>
#include <granit/rendering/pipeline.h>

int main() {
  namespace rd = granit::rendering;
  rd::scene scene(1);
  if (scene.replace({1, 0}, {}).failed())
    return 1;
  auto material = rd::material_template::create(
      {.family = "", .library = {}, .shader = "", .entry = "", .binding = 0, .parameters = {}});
  rd::view observed;
  auto snapshot = scene.publish();
  return snapshot.ok() && observed.consume(snapshot.value(), {}, {32, 16}).ok() &&
                 observed.objects().visible().empty() && material.failed() &&
                 material.error() == rd::material_issue::invalid_definition
             ? 0
             : 1;
}
