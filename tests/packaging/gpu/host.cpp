// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/base/error.h>
#include <caors/containers/vector.h>

extern "C" const void* plugin_category();

void plugin_fill(caors::vector<int>& values);
int main() {
  if (plugin_category() != &caors::error_category())
    return 1;
  caors::vector<int> values;
  plugin_fill(values);
  // 插件内分配，宿主离开作用域时归还。插件和 Runtime 全程存活。
  return values.size() == 1024 && values.back() == 42 ? 0 : 2;
}
