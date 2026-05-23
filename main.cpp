/**
 * @file main.cpp
 * @brief Minimal ImGui overlay template for Ambient SDK.
 *
 * Demonstrates how to:
 *  - Initialize ImGui once on first render using RenderAPI
 *  - Forward touch events to ImGui using TouchAPI with proper finger ownership
 *  - Save and restore GL state around ImGui rendering
 *  - Display a simple "Hello from ImGui" window
 *
 */

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <mutex>

#include "imgui.h"
#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_android.h"
#include "stub.h"

#define LOGD(msg) ClientLog("RenderThread", "ImGuiTemplate", msg)

/** @brief True once ImGui context and backends are initialized. */
static bool g_initialized = false;

/** @brief Current surface width in pixels. Updated each frame. */
static int g_width = 0;

/** @brief Current surface height in pixels. Updated each frame. */
static int g_height = 0;

/**
 * @brief Axis-aligned bounding box used for touch hit-testing.
 *
 * Written on the render thread each frame; read on the touch thread.
 * Access must be guarded by g_boundsMutex.
 */
struct Bounds {
    float x, y, w, h;
    bool  visible;
};

/** @brief Protects g_windowBounds. */
static std::mutex g_boundsMutex;

/** @brief AABB of the ImGui window, updated every frame by DrawUI(). */
static Bounds g_windowBounds = {};

/**
 * @brief True when a popup (combo, modal, tooltip, etc.) is open.
 *
 * When set, ALL touch events are forwarded to ImGui unconditionally
 * so popup-dismiss taps work even outside the main window bounds.
 */
static bool g_anyPopupOpen = false;

/**
 * @brief True while the current finger DOWN was claimed by ImGui.
 *
 * Prevents mid-gesture ownership changes: once a finger is owned
 * by ImGui (DOWN landed inside a visible window) every subsequent
 * MOVE and the final UP for that finger are also forwarded to ImGui
 * and consumed. Cleared on ACTION_UP.
 */
static bool g_imguiFingerOwned = false;

/**
 * @brief Touch callback registered with TouchAPI.
 *
 * Implements proper finger-ownership tracking so that:
 *  - A finger that started inside an ImGui window is fully owned
 *    until ACTION_UP, regardless of where it moves.
 *  - A finger that started outside is never forwarded to ImGui
 *    (prevents phantom clicks when swiping past the window).
 *  - When any popup is open every touch is consumed so the popup
 *    can be dismissed by tapping outside it.
 *
 * @param ev Pointer to the incoming touch event.
 * @return true if the event was consumed; false to pass to the game.
 */
static bool OnTouch(const TouchEvent* ev) {
    if (!g_initialized) return false;

    ImGuiIO& io = ImGui::GetIO();

    if (g_anyPopupOpen) {
        io.AddMousePosEvent(ev->x, ev->y);
        switch (ev->action) {
            case 0: io.AddMouseButtonEvent(0, true);  break;
            case 1: io.AddMouseButtonEvent(0, false); break;
            default: break;
        }
        if (ev->action == 1) {
            g_imguiFingerOwned = false;
        }
        return true;
    }

    if (ev->action == 1) {
        bool wasOwned      = g_imguiFingerOwned;
        g_imguiFingerOwned = false;
        io.AddMouseButtonEvent(0, false);
        return wasOwned;
    }

    if (ev->action == 2) {
        if (g_imguiFingerOwned) {
            io.AddMousePosEvent(ev->x, ev->y);
            return true;
        }
        return false;
    }

    bool windowHit = false;
    {
        std::lock_guard<std::mutex> lk(g_boundsMutex);
        const Bounds& b = g_windowBounds;
        windowHit = b.visible
                 && ev->x >= b.x && ev->x <= b.x + b.w
                 && ev->y >= b.y && ev->y <= b.y + b.h;
    }

    if (windowHit) {
        io.AddMousePosEvent(ev->x, ev->y);
        io.AddMouseButtonEvent(0, true);
        g_imguiFingerOwned = true;
        return true;
    }

    io.AddMouseButtonEvent(0, false);
    return false;
}

/**
 * @brief Initializes ImGui context and OpenGL/Android backends.
 *
 * Called once on the first render frame. Guards against re-entry
 * with the g_initialized flag.
 */
static void SetupImGui() {
    if (g_initialized) return;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io    = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.FontGlobalScale = 1.4f;

    ImGui_ImplAndroid_Init();
    ImGui_ImplOpenGL3_Init("#version 300 es");

    g_initialized = true;
    LOGD("ImGui initialized");
}

/**
 * @brief Draws the ImGui UI each frame and updates hit-test bounds.
 *
 * Writes the current window position/size into g_windowBounds so
 * OnTouch() can hit-test without querying ImGui off the render thread.
 * Also updates g_anyPopupOpen for the popup-gate in OnTouch().
 */
static void DrawUI() {
    ImGui::Begin("Hello");
    ImGui::Text("Hello from ImGui!");

    {
        ImVec2 pos  = ImGui::GetWindowPos();
        ImVec2 size = ImGui::GetWindowSize();
        std::lock_guard<std::mutex> lk(g_boundsMutex);
        g_windowBounds = { pos.x, pos.y, size.x, size.y, true };
    }

    ImGui::End();

    g_anyPopupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
}

/**
 * @brief Render callback registered with RenderAPI.
 *
 * Invoked every frame after Minecraft finishes its draw calls
 * but before buffer swap. Saves and restores all GL state that
 * ImGui may clobber so the game is unaffected.
 */
static void OnRender() {
    EGLDisplay dpy  = eglGetCurrentDisplay();
    EGLSurface surf = eglGetCurrentSurface(EGL_DRAW);
    if (dpy != EGL_NO_DISPLAY && surf != EGL_NO_SURFACE) {
        EGLint w = 0, h = 0;
        eglQuerySurface(dpy, surf, EGL_WIDTH,  &w);
        eglQuerySurface(dpy, surf, EGL_HEIGHT, &h);
        g_width  = (int)w;
        g_height = (int)h;
    }

    if (g_width <= 0 || g_height <= 0) return;

    SetupImGui();

    GLint last_active_texture;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &last_active_texture);
    glActiveTexture(GL_TEXTURE0);
    GLint last_tex0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &last_tex0);
    glActiveTexture(last_active_texture);

    GLint last_prog;         glGetIntegerv(GL_CURRENT_PROGRAM,              &last_prog);
    GLint last_array_buf;    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,         &last_array_buf);
    GLint last_element_buf;  glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &last_element_buf);
    GLint last_fbo;          glGetIntegerv(GL_FRAMEBUFFER_BINDING,          &last_fbo);
    GLint last_viewport[4];  glGetIntegerv(GL_VIEWPORT,                     last_viewport);
    GLboolean last_scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean last_depth   = glIsEnabled(GL_DEPTH_TEST);
    GLboolean last_blend   = glIsEnabled(GL_BLEND);

    ImGuiIO& io    = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)g_width, (float)g_height);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame(g_width, g_height);
    ImGui::NewFrame();

    DrawUI();

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    glUseProgram(last_prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, last_tex0);
    glActiveTexture(last_active_texture);
    glBindBuffer(GL_ARRAY_BUFFER,         last_array_buf);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, last_element_buf);
    glBindFramebuffer(GL_FRAMEBUFFER,     last_fbo);
    glViewport(last_viewport[0], last_viewport[1], last_viewport[2], last_viewport[3]);

    if (last_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (last_depth)   glEnable(GL_DEPTH_TEST);   else glDisable(GL_DEPTH_TEST);
    if (last_blend)   glEnable(GL_BLEND);        else glDisable(GL_BLEND);
}

/**
 * @brief Library constructor — registers render and touch callbacks
 *        with the Ambient SDK immediately on load.
 */
__attribute__((constructor))
void init() {
    LOGD("ImGui template init");
    RenderAPI::Register(OnRender);
    TouchAPI::RegisterCallback(OnTouch);
}

/**
 * @brief Library destructor — unregisters all Ambient SDK callbacks.
 *
 * Prevents dangling callbacks if the library is unloaded at runtime.
 */
__attribute__((destructor))
void shutdown() {
    TouchAPI::UnregisterCallback(OnTouch);
    RenderAPI::Unregister(OnRender);
}
