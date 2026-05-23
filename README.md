# ImGui Ambient Template

Minimal ImGui overlay template for mods built against the **Ambient SDK**.  
Shows a single "Hello from ImGui!" window. Replace `DrawUI()` with your own widgets.

---

## Files needed

| File | Purpose |
|------|---------|
| `main.cpp` | Entry point — render + touch callbacks |
| `stub.h` | Ambient SDK declarations (`RenderAPI`, `TouchAPI`, `ClientLog`) |
| `imgui.h` + backends | ImGui core + `imgui_impl_opengl3` + `imgui_impl_android` |

---

## How it works

### Initialization
`init()` runs at library load via `__attribute__((constructor))`.  
Registers `OnRender` with `RenderAPI` and `OnTouch` with `TouchAPI`.  
ImGui context is created lazily on the **first render frame** once EGL surface size is known.

### Render loop (`OnRender`)
Called every frame by Ambient after Minecraft finishes drawing.

1. Query surface size via EGL
2. Init ImGui once (`SetupImGui`)
3. Save all GL state that ImGui clobbers
4. Run ImGui frame → `DrawUI()` → render
5. Restore GL state

### Touch (`OnTouch`)
Proper finger-ownership model — matches Ambient production builds:

| Action | Behaviour |
|--------|-----------|
| `ACTION_DOWN` inside window | Claimed by ImGui, game blocked |
| `ACTION_DOWN` outside window | Passed to game |
| `ACTION_MOVE` | Forwarded only if finger was claimed on DOWN |
| `ACTION_UP` | Releases ownership; consumed only if finger was owned |
| Any action while popup open | Always consumed so popups can dismiss |

### Bounds tracking
`DrawUI()` writes the window's screen-space AABB into `g_windowBounds` (mutex-guarded) every frame.  
`OnTouch()` reads it for hit-testing without touching ImGui off the render thread.

### Cleanup
`shutdown()` via `__attribute__((destructor))` unregisters both callbacks on unload.

---

## Adding your own UI

Edit `DrawUI()` in `main.cpp`:

```cpp
static void DrawUI() {
    ImGui::Begin("My Mod");

    // your widgets here
    ImGui::Text("Hello!");
    ImGui::Checkbox("Enable thing", &my_flag);

    // keep bounds update — required for touch to work
    {
        ImVec2 pos  = ImGui::GetWindowPos();
        ImVec2 size = ImGui::GetWindowSize();
        std::lock_guard<std::mutex> lk(g_boundsMutex);
        g_windowBounds = { pos.x, pos.y, size.x, size.y, true };
    }

    ImGui::End();

    g_anyPopupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
}
```

> **Don't remove the bounds update block** — touch hit-testing breaks without it.

---

## Cleanup checklist when adapting

- [ ] Replace `DrawUI()` contents with your widgets
- [ ] Keep the `g_windowBounds` write inside every `ImGui::Begin/End` block
- [ ] If you add multiple windows, maintain one `Bounds` per window and hit-test all of them in `OnTouch`