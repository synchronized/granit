// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <SDL3/SDL_version.h>
#include <imgui.h>

int main() { return SDL_GetVersion() == SDL_VERSION && IMGUI_CHECKVERSION() ? 0 : 1; }
