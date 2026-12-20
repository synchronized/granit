# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

target_sources(granit_gpu_contract PRIVATE
  compile_test.cpp
  definition_test.cpp
)
granit_contract(render_graph.definition "[graph]" render_graph)
