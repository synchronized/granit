// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/base/error.h>

extern "C" const void* plugin_category();

int main() { return plugin_category() == &caors::error_category() ? 0 : 1; }
