#include "imgui.h"
#include "imgui_impl_glfw.h"

#ifdef _WIN32
#include "imgui_sw.hpp"
#include "imgui_impl_opengl3.h"
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <vector>
#elif defined(__APPLE__)
#include "imgui_impl_opengl3.h"
#define GL_SILENCE_DEPRECATION
#include <GLFW/glfw3.h>
#else
#include "imgui_impl_opengl2.h"
#define GL_SILENCE_DEPRECATION
#include <GLFW/glfw3.h>
#endif

#include "Gui.h"
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#endif

static void glfw_error_callback(int error, const char* description)
{
    fprintf(stderr, "GLFW Error %d: %s\n", error, description);
}

void SetupImGuiStyle()
{
    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_Text]                  = ImVec4(0.90f, 0.90f, 0.90f, 1.00f);
    style.Colors[ImGuiCol_TextDisabled]          = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
    style.Colors[ImGuiCol_WindowBg]              = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
    style.Colors[ImGuiCol_ChildBg]               = ImVec4(0.12f, 0.13f, 0.16f, 1.00f);
    style.Colors[ImGuiCol_PopupBg]               = ImVec4(0.08f, 0.09f, 0.11f, 0.94f);
    style.Colors[ImGuiCol_Border]                = ImVec4(0.20f, 0.22f, 0.27f, 1.00f);
    style.Colors[ImGuiCol_BorderShadow]          = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    style.Colors[ImGuiCol_FrameBg]               = ImVec4(0.18f, 0.20f, 0.25f, 1.00f);
    style.Colors[ImGuiCol_FrameBgHovered]        = ImVec4(0.25f, 0.27f, 0.33f, 1.00f);
    style.Colors[ImGuiCol_FrameBgActive]         = ImVec4(0.31f, 0.34f, 0.40f, 1.00f);
    style.Colors[ImGuiCol_TitleBg]               = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
    style.Colors[ImGuiCol_TitleBgActive]         = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
    style.Colors[ImGuiCol_TitleBgCollapsed]      = ImVec4(0.00f, 0.00f, 0.00f, 0.51f);
    style.Colors[ImGuiCol_MenuBarBg]             = ImVec4(0.12f, 0.13f, 0.16f, 1.00f);
    style.Colors[ImGuiCol_ScrollbarBg]           = ImVec4(0.08f, 0.09f, 0.11f, 0.53f);
    style.Colors[ImGuiCol_ScrollbarGrab]         = ImVec4(0.31f, 0.31f, 0.31f, 1.00f);
    style.Colors[ImGuiCol_ScrollbarGrabHovered]  = ImVec4(0.41f, 0.41f, 0.41f, 1.00f);
    style.Colors[ImGuiCol_ScrollbarGrabActive]   = ImVec4(0.51f, 0.51f, 0.51f, 1.00f);
    style.Colors[ImGuiCol_CheckMark]             = ImVec4(0.00f, 0.50f, 1.00f, 1.00f);
    style.Colors[ImGuiCol_SliderGrab]            = ImVec4(0.24f, 0.52f, 0.88f, 1.00f);
    style.Colors[ImGuiCol_SliderGrabActive]      = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
    style.Colors[ImGuiCol_Button]                = ImVec4(0.18f, 0.20f, 0.25f, 1.00f);
    style.Colors[ImGuiCol_ButtonHovered]         = ImVec4(0.25f, 0.27f, 0.33f, 1.00f);
    style.Colors[ImGuiCol_ButtonActive]          = ImVec4(0.31f, 0.34f, 0.40f, 1.00f);
    style.Colors[ImGuiCol_Header]                = ImVec4(0.22f, 0.24f, 0.30f, 1.00f);
    style.Colors[ImGuiCol_HeaderHovered]         = ImVec4(0.25f, 0.27f, 0.33f, 1.00f);
    style.Colors[ImGuiCol_HeaderActive]          = ImVec4(0.31f, 0.34f, 0.40f, 1.00f);
    style.Colors[ImGuiCol_Separator]             = ImVec4(0.20f, 0.22f, 0.27f, 1.00f);
    style.Colors[ImGuiCol_SeparatorHovered]      = ImVec4(0.25f, 0.27f, 0.33f, 1.00f);
    style.Colors[ImGuiCol_SeparatorActive]       = ImVec4(0.31f, 0.34f, 0.40f, 1.00f);
    style.Colors[ImGuiCol_PlotHistogram]         = ImVec4(1.00f, 0.76f, 0.03f, 1.00f); // Yellow
    style.Colors[ImGuiCol_PlotHistogramHovered]  = ImVec4(1.00f, 0.86f, 0.23f, 1.00f);
    
    style.WindowRounding = 0.0f;
    style.ChildRounding = 4.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 4.0f;
    style.ScrollbarRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;
}

int main(int, char**)
{
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
#ifdef _WIN32
        MessageBoxA(NULL, "Failed to initialize GLFW", "Error", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }

    bool use_software_renderer = false;
    GLFWwindow* window = nullptr;
    const char* glsl_version = "#version 130";

#ifdef _WIN32
    // Windows: Try OpenGL 3.0 first
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    window = glfwCreateWindow(1280, 720, "NanoCNC", nullptr, nullptr);
    if (!window) {
        // Fallback to Software Renderer
        use_software_renderer = true;
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API); 
        window = glfwCreateWindow(1280, 720, "NanoCNC (Software Renderer Mode)", nullptr, nullptr);
    } else {
        glfwMakeContextCurrent(window);
        glfwSwapInterval(1); // Enable vsync
    }
#elif defined(__APPLE__)
    glsl_version = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    window = glfwCreateWindow(1280, 720, "NanoCNC", nullptr, nullptr);
    if (window) {
        glfwMakeContextCurrent(window);
        glfwSwapInterval(1); // Enable vsync
    }
#else
    // Linux generic OpenGL 2
    window = glfwCreateWindow(1280, 720, "NanoCNC", nullptr, nullptr);
    if (window) {
        glfwMakeContextCurrent(window);
        glfwSwapInterval(1); // Enable vsync
    }
#endif

    if (window == nullptr) {
        return 1;
    }

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    // Load Fonts
    ImFontConfig font_cfg;
    font_cfg.FontDataOwnedByAtlas = false;
#ifdef _WIN32
    // Windows 7 uses msyh.ttf, Windows 10 uses msyh.ttc
    if (GetFileAttributesA("c:\\Windows\\Fonts\\msyh.ttc") != INVALID_FILE_ATTRIBUTES) {
        Gui::g_font_normal = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\msyh.ttc", 20.0f, &font_cfg, io.Fonts->GetGlyphRangesChineseFull());
    } else if (GetFileAttributesA("c:\\Windows\\Fonts\\msyh.ttf") != INVALID_FILE_ATTRIBUTES) {
        Gui::g_font_normal = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\msyh.ttf", 20.0f, &font_cfg, io.Fonts->GetGlyphRangesChineseFull());
    } else if (GetFileAttributesA("c:\\Windows\\Fonts\\simsun.ttc") != INVALID_FILE_ATTRIBUTES) {
        Gui::g_font_normal = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\simsun.ttc", 20.0f, &font_cfg, io.Fonts->GetGlyphRangesChineseFull());
    } else {
        Gui::g_font_normal = io.Fonts->AddFontDefault();
    }

    if (GetFileAttributesA("c:\\Windows\\Fonts\\segoeuib.ttf") != INVALID_FILE_ATTRIBUTES) {
        Gui::g_font_huge = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\segoeuib.ttf", 80.0f, &font_cfg, io.Fonts->GetGlyphRangesDefault());
    } else {
        Gui::g_font_huge = io.Fonts->AddFontDefault();
    }
#elif defined(__APPLE__)
    FILE* f = fopen("/System/Library/Fonts/STHeiti Light.ttc", "rb");
    if (f) {
        fclose(f);
        Gui::g_font_normal = io.Fonts->AddFontFromFileTTF("/System/Library/Fonts/STHeiti Light.ttc", 16.0f, &font_cfg, io.Fonts->GetGlyphRangesChineseFull());
        Gui::g_font_huge = io.Fonts->AddFontFromFileTTF("/System/Library/Fonts/STHeiti Light.ttc", 72.0f, &font_cfg, io.Fonts->GetGlyphRangesDefault());
    } else {
        f = fopen("/System/Library/Fonts/Hiragino Sans GB.ttc", "rb");
        if (f) {
            fclose(f);
            Gui::g_font_normal = io.Fonts->AddFontFromFileTTF("/System/Library/Fonts/Hiragino Sans GB.ttc", 16.0f, &font_cfg, io.Fonts->GetGlyphRangesChineseFull());
            Gui::g_font_huge = io.Fonts->AddFontFromFileTTF("/System/Library/Fonts/Hiragino Sans GB.ttc", 72.0f, &font_cfg, io.Fonts->GetGlyphRangesDefault());
        } else {
            Gui::g_font_normal = io.Fonts->AddFontDefault();
            Gui::g_font_huge = io.Fonts->AddFontDefault();
        }
    }
#else
    Gui::g_font_normal = io.Fonts->AddFontDefault();
    Gui::g_font_huge = io.Fonts->AddFontDefault();
#endif

    // Setup Dear ImGui style
    ImGui::StyleColorsDark();
    SetupImGuiStyle();

    // Setup Platform/Renderer backends
#ifdef _WIN32
    if (use_software_renderer) {
        ImGui_ImplGlfw_InitForOther(window, true);
        imgui_sw::bind_imgui_painting();
    } else {
        ImGui_ImplGlfw_InitForOpenGL(window, true);
        ImGui_ImplOpenGL3_Init(glsl_version);
    }
#elif defined(__APPLE__)
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);
#else
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL2_Init();
#endif

    ImVec4 clear_color = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
#ifdef _WIN32
    std::vector<uint32_t> pixels;
    HWND hwnd = glfwGetWin32Window(window);
#endif

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        // Start the Dear ImGui frame
#ifdef _WIN32
        if (!use_software_renderer) {
            ImGui_ImplOpenGL3_NewFrame();
        }
#elif defined(__APPLE__)
        ImGui_ImplOpenGL3_NewFrame();
#else
        ImGui_ImplOpenGL2_NewFrame();
#endif
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // Render Main UI
        Gui::Render();

        // Rendering
        ImGui::Render();

#ifdef _WIN32
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        
        if (use_software_renderer) {
            if (display_w > 0 && display_h > 0)
            {
                if (pixels.size() != (size_t)(display_w * display_h)) {
                    pixels.resize(display_w * display_h);
                }
                
                // Clear background
                uint32_t clear_r = (uint32_t)(clear_color.x * 255.0f);
                uint32_t clear_g = (uint32_t)(clear_color.y * 255.0f);
                uint32_t clear_b = (uint32_t)(clear_color.z * 255.0f);
                uint32_t clear_pixel = (0xFF << 24) | (clear_b << 16) | (clear_g << 8) | clear_r; 
                
                for (size_t i = 0; i < pixels.size(); ++i) {
                    pixels[i] = clear_pixel;
                }

                imgui_sw::paint_imgui(pixels.data(), display_w, display_h);

                // FIX COLOR INVERSION (Swap Red and Blue for BGRA Windows GDI format)
                for (size_t i = 0; i < pixels.size(); ++i) {
                    uint32_t c = pixels[i];
                    pixels[i] = (c & 0xFF00FF00) | ((c & 0x00FF0000) >> 16) | ((c & 0x000000FF) << 16);
                }

                HDC hdc = GetDC(hwnd);
                if (hdc) {
                    BITMAPINFO bmi = {};
                    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bmi.bmiHeader.biWidth = display_w;
                    bmi.bmiHeader.biHeight = -display_h; // Top-down
                    bmi.bmiHeader.biPlanes = 1;
                    bmi.bmiHeader.biBitCount = 32;
                    bmi.bmiHeader.biCompression = BI_RGB;

                    StretchDIBits(hdc, 0, 0, display_w, display_h, 0, 0, display_w, display_h, pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                    ReleaseDC(hwnd, hdc);
                }
            }
        } else {
            glViewport(0, 0, display_w, display_h);
            glClearColor(clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        }
#else
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w);
        glClear(GL_COLOR_BUFFER_BIT);

#ifdef __APPLE__
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
#else
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
#endif
#endif // _WIN32

        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
        {
#ifdef _WIN32
            if (use_software_renderer) {
                // Software renderer doesn't natively support platform windows (viewports) easily via standard backends
                ImGui::UpdatePlatformWindows();
            } else {
                GLFWwindow* backup_current_context = glfwGetCurrentContext();
                ImGui::UpdatePlatformWindows();
                ImGui::RenderPlatformWindowsDefault();
                glfwMakeContextCurrent(backup_current_context);
            }
#else
            GLFWwindow* backup_current_context = glfwGetCurrentContext();
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
            glfwMakeContextCurrent(backup_current_context);
#endif
        }

#ifdef _WIN32
        if (use_software_renderer) {
            Sleep(16); // Delay to prevent 100% CPU loop
        } else {
            glfwSwapBuffers(window);
        }
#else
        glfwSwapBuffers(window);
#endif
    }

    // Cleanup
#ifdef _WIN32
    if (use_software_renderer) {
        imgui_sw::unbind_imgui_painting();
    } else {
        ImGui_ImplOpenGL3_Shutdown();
    }
#elif defined(__APPLE__)
    ImGui_ImplOpenGL3_Shutdown();
#else
    ImGui_ImplOpenGL2_Shutdown();
#endif
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
