# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

target_sources(granit_gpu_contract PRIVATE
  canvas/canvas_test.cpp
  environment/environment_test.cpp
  image_regression_test.cpp
  lighting/lighting_test.cpp
  material/surface_test.cpp
  shadow/shadow_test.cpp
)
granit_contract(standard.canvas "[standard_canvas]" standard canvas)
granit_contract(standard.environment "[standard_environment]" standard environment)
granit_contract(standard.image_regression "[standard_image_regression]" standard image_regression)
granit_contract(standard.lighting "[standard_lighting]" standard lighting)
granit_contract(standard.material "[standard_material]" standard material)
granit_contract(standard.shadow "[standard_shadow]" standard shadow)
granit_contract(standard.device "[standard_device]" standard gpu)
