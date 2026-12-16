#pragma once

#include <cstdint>
#include <memory>

namespace ember {

struct InputState {
    bool keys[256] = {};        // held, indexed by lower-case ASCII (27 = Escape, 32 = Space)
    bool keysPressed[256] = {}; // went down this frame
    bool mouseDown = false;
    float mouseDeltaX = 0.0f;   // while dragging, this frame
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

    const InputState& Input() const { return input_; }

protected:
    InputState input_;
};

} // namespace ember
