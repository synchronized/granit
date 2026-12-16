# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
if(NOT GRANIT_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
  message(FATAL_ERROR "请指定 GRANIT_VERSION，格式为 x.y.z")
endif()

# 两个发布入口均从仓库根目录运行，精确匹配版本以免误取其他补丁或专项记录。
set(page "docs/versions/v${GRANIT_VERSION}.md")
set(record "docs/versions/v${GRANIT_VERSION}-acceptance.md")

# 已归档的发行线按原版本成对读取。禁止跨目录拼接证据或掩盖新版本缺页。
if(GRANIT_VERSION VERSION_LESS_EQUAL "0.74.1" AND NOT EXISTS "${page}" AND NOT EXISTS "${record}")
  set(page "legacy/${page}")
  set(record "legacy/${record}")
endif()

function(read_section path heading output)
  file(READ "${path}" content)
  string(FIND "\n${content}" "\n## ${heading}\n" start)
  if(start EQUAL -1)
    message(FATAL_ERROR "${path} 缺少章节「${heading}」")
  endif()
  string(LENGTH "## ${heading}\n" length)
  math(EXPR start "${start} + ${length}")
  string(SUBSTRING "${content}" ${start} -1 body)
  string(FIND "\n${body}" "\n## " end)
  if(NOT end EQUAL -1)
    string(SUBSTRING "${body}" 0 ${end} body)
  endif()
  string(STRIP "${body}" body)
  if(body STREQUAL "")
    message(FATAL_ERROR "${path} 的「${heading}」为空")
  endif()
  set(${output} "${body}" PARENT_SCOPE)
endfunction()

read_section("${page}" "状态" state)
read_section("${page}" "实施计划" plan)
read_section("${page}" "发布门槛" criteria)
if(state MATCHES "规划中|实施中" OR NOT plan MATCHES "^\\*\\*已完成。\\*\\*")
  message(FATAL_ERROR "${page} 的版本或实施计划尚未收口")
endif()
read_section("${record}" "发布状态" publication)

string(REPLACE "." "[.]" pattern "${GRANIT_VERSION}")
file(STRINGS CHANGELOG.md headings REGEX "^## ${pattern} - .+" ENCODING UTF-8)
list(LENGTH headings count)
if(NOT count EQUAL 1)
  message(FATAL_ERROR "CHANGELOG.md 必须包含唯一的 ${GRANIT_VERSION} 版本标题")
endif()
string(SUBSTRING "${headings}" 3 -1 heading)
read_section("CHANGELOG.md" "${heading}" changes)
