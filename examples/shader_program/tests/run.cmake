# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

execute_process(COMMAND "${program}" "${validator}" "${tint}"
  OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
foreach(format IN ITEMS SPIR-V WGSL)
  string(REGEX MATCHALL "${format} [^ ]+ [1-9][0-9]* bytes" stages "${output}")
  list(LENGTH stages count)
  if(NOT count EQUAL 2)
    message(FATAL_ERROR "${format} 应交付两个非空阶段，实际输出为 ${output}")
  endif()
endforeach()
