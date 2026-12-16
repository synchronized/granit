# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 让使用方在宿主的 imgui.h、索引宽度和编译定义下实例化适配器。
function(granit_add_imgui_renderer imgui_target)
  if(NOT TARGET "${imgui_target}")
    message(FATAL_ERROR "缺少宿主 ImGui 目标：${imgui_target}")
  endif()
  if(TARGET granit::imgui)
    get_target_property(bound granit::imgui GRANIT_IMGUI_TARGET)
    if(NOT bound STREQUAL imgui_target)
      message(FATAL_ERROR "同一适配器不能混用多个 ImGui 目标")
    endif()
    return()
  endif()
  add_library(granit::imgui INTERFACE IMPORTED)
  set_target_properties(granit::imgui PROPERTIES
    GRANIT_IMGUI_TARGET "${imgui_target}"
    INTERFACE_LINK_LIBRARIES "granit::rendering;${imgui_target}")
endfunction()
