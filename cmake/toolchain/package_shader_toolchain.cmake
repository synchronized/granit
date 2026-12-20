# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

foreach(required STAGE GENERATOR TINT DAWN_VERSION TINT_REVISION
                 DAWN_LICENSE_FILES)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "缺少 ${required}")
  endif()
endforeach()

cmake_path(ABSOLUTE_PATH STAGE NORMALIZE OUTPUT_VARIABLE stage_absolute)
if(EXISTS "${stage_absolute}")
  message(FATAL_ERROR "STAGE 已存在，拒绝覆盖：${stage_absolute}")
endif()
foreach(tool TINT GENERATOR)
  if(NOT EXISTS "${${tool}}" OR IS_DIRECTORY "${${tool}}")
    message(FATAL_ERROR "${tool} 不是有效文件：${${tool}}")
  endif()
endforeach()

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef temporary_suffix)
set(working_stage "${stage_absolute}.tmp-${temporary_suffix}")
file(MAKE_DIRECTORY "${working_stage}/bin")
if(CMAKE_HOST_WIN32)
  set(executable_suffix ".exe")
else()
  set(executable_suffix "")
endif()

set(relative_path "bin/tint${executable_suffix}")
file(COPY_FILE "${TINT}" "${working_stage}/${relative_path}")
if(NOT CMAKE_HOST_WIN32)
  file(
    CHMOD "${working_stage}/${relative_path}"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ
                WORLD_EXECUTE
  )
endif()
set(tool_files "${relative_path}")

foreach(component DAWN)
  string(TOLOWER "${component}" component_directory)
  file(MAKE_DIRECTORY "${working_stage}/licenses/${component_directory}")
  foreach(license_file IN LISTS ${component}_LICENSE_FILES)
    if(NOT EXISTS "${license_file}" OR IS_DIRECTORY "${license_file}")
      message(FATAL_ERROR "${component} 许可证不是有效文件：${license_file}")
    endif()
    cmake_path(GET license_file FILENAME license_name)
    set(relative_path "licenses/${component_directory}/${license_name}")
    if(EXISTS "${working_stage}/${relative_path}")
      message(FATAL_ERROR "${component} 许可证目标名称冲突：${license_name}")
    endif()
    file(COPY_FILE "${license_file}" "${working_stage}/${relative_path}")
    list(APPEND license_files "${relative_path}")
  endforeach()
endforeach()

execute_process(
  COMMAND
    "${CMAKE_COMMAND}" -DSTAGE=${working_stage}
    -DOUTPUT=${working_stage}/shader-toolchain.json
    -DDAWN_VERSION=${DAWN_VERSION}
    -DTINT_REVISION=${TINT_REVISION} "-DTOOL_FILES=${tool_files}"
    "-DLICENSE_FILES=${license_files}" -P "${GENERATOR}"
  RESULT_VARIABLE manifest_result
  OUTPUT_VARIABLE manifest_output
  ERROR_VARIABLE manifest_error
)
if(NOT manifest_result EQUAL 0)
  message(FATAL_ERROR "生成工具链包清单失败：${manifest_output}${manifest_error}")
endif()
file(RENAME "${working_stage}" "${stage_absolute}")
