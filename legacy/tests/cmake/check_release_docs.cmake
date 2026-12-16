# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
set(gate "${CMAKE_CURRENT_LIST_DIR}/../../../scripts/check_release_docs.cmake")
set(root "${CMAKE_CURRENT_BINARY_DIR}/release-docs-test")
set(dir "${root}/docs/versions")
file(MAKE_DIRECTORY "${dir}")

set(version "1.2.3")
function(check_gate expected)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" "-DGRANIT_VERSION=${version}" -P "${gate}"
    WORKING_DIRECTORY "${root}"
    RESULT_VARIABLE result
    ERROR_VARIABLE error
    ENCODING UTF-8
  )
  if(expected STREQUAL "通过")
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "有效版本被拒绝：${error}")
    endif()
  elseif(result EQUAL 0 OR NOT error MATCHES "${expected}")
    message(FATAL_ERROR "未按预期拒绝（${expected}）：${error}")
  endif()
endfunction()

set(page "${dir}/v1.2.3.md")
set(record "${dir}/v1.2.3-acceptance.md")
set(valid "## 状态\n候选\n## 实施计划\n**已完成。** 回归通过\n## 发布门槛\n验证完成\n")
set(changes "## 1.2.3 - 2026-01-01\n")
file(WRITE "${root}/CHANGELOG.md" "${changes}修复缺陷\n")
file(WRITE "${page}" "${valid}")
file(WRITE "${record}" "## 发布状态\n候选验收完成\n")
check_gate("通过")

foreach(field IN ITEMS 状态 实施计划 发布门槛)
  string(REPLACE "## ${field}" "## 其他" invalid "${valid}")
  file(WRITE "${page}" "${invalid}")
  check_gate("${field}")
endforeach()
string(REPLACE "已完成" "实施中" invalid "${valid}")
file(WRITE "${page}" "${invalid}")
check_gate("尚未收口")
string(REPLACE "候选" "规划中" invalid "${valid}")
file(WRITE "${page}" "${invalid}")
check_gate("尚未收口")
file(WRITE "${page}" "${valid}")

# 相邻补丁版本不能代替目标版本，后续章节也不能填补空内容。
file(RENAME "${record}" "${dir}/v1.2.30-acceptance.md")
check_gate("v1.2.3-acceptance.md")
file(WRITE "${record}" "## 验收\n完成\n")
check_gate("发布状态")
file(WRITE "${record}" "## 发布状态\n\n## 其他\n通过\n")
check_gate("为空")
file(WRITE "${record}" "## 发布状态\n候选验收完成\n")
file(WRITE "${root}/CHANGELOG.md" "${changes}\n## 1.2.2 - 2025-12-31\n旧内容\n")
check_gate("为空")
file(WRITE "${root}/CHANGELOG.md" "${changes}一\n${changes}二\n")
check_gate("唯一")

# 使用独立目录验证归档版本。任一新位置的文件存在时，不允许从另一处补全。
set(root "${CMAKE_CURRENT_BINARY_DIR}/release-docs-archive-test")
set(version "0.74.1")
set(archive "${root}/legacy/docs/versions")
file(MAKE_DIRECTORY "${archive}")
file(WRITE "${archive}/v${version}.md" "${valid}")
file(WRITE "${archive}/v${version}-acceptance.md" "## 发布状态\n已发布\n")
file(WRITE "${root}/CHANGELOG.md" "## ${version} - 2026-01-01\n修复缺陷\n")
check_gate("通过")
set(root "${CMAKE_CURRENT_BINARY_DIR}/release-docs-mixed-test")
file(MAKE_DIRECTORY "${root}/docs/versions")
file(COPY "${archive}/" DESTINATION "${root}/legacy/docs/versions")
file(WRITE "${root}/CHANGELOG.md" "## ${version} - 2026-01-01\n修复缺陷\n")
file(WRITE "${root}/docs/versions/v${version}.md" "${valid}")
check_gate("acceptance.md")
