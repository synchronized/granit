# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 使用宿主可执行文件的绝对路径，避免 CTest 给它加上目标平台的模拟器。
add_test(NAME viewer.web_shaders COMMAND "$<TARGET_FILE:granit_shader_compiler>"
  inspect "${shader_dir}/standard.grshlib" --stats)
set_tests_properties(viewer.web_shaders PROPERTIES
  PASS_REGULAR_EXPRESSION "webgpu programs=[1-9][0-9]* stages=[1-9]"
  FAIL_REGULAR_EXPRESSION "vulkan programs="
  LABELS "examples;model_viewer;host" TIMEOUT 30)
