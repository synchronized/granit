// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

// 轮询及逐资源操作频率高，仅在宿主启用详细 CPU 采集时记录。
#ifdef CAORS_PROFILE_TRACY
#include <caors/profiling/profiling.h>
#define GRANIT_PROFILE_DETAIL(name) CAORS_PROFILE_DETAIL_SCOPE(name)
#else
#define GRANIT_PROFILE_DETAIL(name) ((void)0)
#endif
