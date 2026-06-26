#pragma once
#include "imgui.h"

namespace Gui {
    extern ImFont* g_font_normal;
    extern ImFont* g_font_large;
    extern ImFont* g_font_huge;
    void Init();
    void Render();
    void Shutdown();
}
