# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 同时检查结果和退出码，避免正确打印后排空失败仍通过。
execute_process(COMMAND "${PROGRAM}" RESULT_VARIABLE status OUTPUT_VARIABLE output
  OUTPUT_STRIP_TRAILING_WHITESPACE)
message(STATUS "${output}")
if(NOT status STREQUAL "0")
  message(FATAL_ERROR "${EXAMPLE} 退出失败 ${status}")
endif()

set(expected "4 bytes, first byte 0")
if(EXAMPLE STREQUAL "gpu_minimal" AND NOT BYTE_ORDER STREQUAL "BIG_ENDIAN")
  set(expected "4 bytes, first byte 42")
elseif(EXAMPLE STREQUAL "forward_rendering")
  set(expected "65536 bytes, first byte [0-9]+")
endif()
if(NOT output MATCHES "(^|\n)read ${expected}$")
  message(FATAL_ERROR "${EXAMPLE} 回读不符合预期 ${expected}")
endif()
