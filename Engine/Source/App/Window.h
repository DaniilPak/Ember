#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ember {

struct InputState {
    bool keys[256] = {};        // held, indexed by lower-case ASCII (27 = Escape, 32 = Space). A key is
                                // named by its place on a US keyboard, whatever layout is selected.
    bool keysPressed[256] = {}; // went down this frame. Escape is the application's to act on.
    bool mouseDown = false;      // left button
    bool rightMouseDown = false;
    bool shift = false;
    float mouseDeltaX = 0.0f;   // this frame, while dragging with either button or while the mouse is captured
    float mouseDeltaY = 0.0f;
    float scroll = 0.0f;        // this frame
};

class Window {
public:
    static std::unique_ptr<Window> Create(const char* title, uint32_t width, uint32_t height);
    virtual ~Window() = default;

    // Processes pending OS events and refreshes Input(). Returns false once the window is closed.
    virtual bool PumpEvents() = 0;

    // CAMetalLayer* of the content view.
    virtual void* NativeLayer() const = 0;

    // Size of the drawable in pixels.
    virtual void DrawableSize(uint32_t& width, uint32_t& height) const = 0;

    // A list of choices shown over the picture. While it is open Input() stays empty, and
    // the menu itself takes the keys: up/down and Return, a digit for that row, or a click.
    // Escape closes it without a choice. `selected` is the row highlighted at first.
    virtual void OpenMenu(const char* title, const std::vector<std::string>& items, int selected) = 0;
    virtual void CloseMenu() = 0;
    virtual bool MenuOpen() const = 0;
    // The row chosen since the last call, or -1. Choosing closes the menu.
    virtual int TakeMenuChoice() = 0;

    // Asks the window to close; PumpEvents() then returns false.
    virtual void RequestClose() = 0;

    // Captured, the pointer is hidden and held still and every movement reaches
    // Input().mouseDelta, as a first-person game wants. The window lets go by itself while the
    // menu is open or another app is in front, and takes it again on the next call.
    virtual void SetMouseCaptured(bool captured) = 0;

    virtual void SetTitle(const char* title) = 0;

    // Puts a key going down or up into the event queue as if it had been typed
    // (27 = Escape, 13 = Return, 1 = up, 2 = down). For automated runs.
    virtual void InjectKey(int key, bool down) = 0;

    const InputState& Input() const { return input_; }

protected:
    InputState input_;
};

} // namespace ember
