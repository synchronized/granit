# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

foreach(example IN ITEMS gpu_minimal graph_minimal forward_rendering)
  if(TARGET granit_${example})
    add_test(NAME headless.${example} COMMAND "${CMAKE_COMMAND}"
      "-DPROGRAM=$<TARGET_FILE:granit_${example}>" "-DEXAMPLE=${example}"
      "-DBYTE_ORDER=${CMAKE_CXX_BYTE_ORDER}" -P "${CMAKE_CURRENT_LIST_DIR}/run.cmake")
    set_tests_properties(headless.${example} PROPERTIES TIMEOUT 45 LABELS "examples;headless;backend")
    if(WIN32)
      set(runtime caors::caors)
      if(TARGET caors_runtime::caors)
        set(runtime caors_runtime::caors)
      endif()
      set_property(TEST headless.${example} PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:granit::gpu>"
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:${runtime}>")
    endif()
  endif()
endforeach()
