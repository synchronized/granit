# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

target_sources(granit_gpu_contract PRIVATE
  material_test.cpp
  scene_test.cpp
)
granit_contract(rendering.material "[rendering_material]" rendering material)
granit_contract(rendering.scene "[rendering_scene]" rendering scene)
granit_contract(rendering.device "[rendering_device]" rendering gpu)
