// SliderPush.h - one slider that pushes a second setting along ("Follow distance"
// lowers "Stop distance" when it comes too close). Pure: no ImGui (tests/test_ui.cpp).
//
// The push is measured from the value the second setting had when the drag began:
// dragging down and back up in one go leaves it as it was, and so do the digits in
// between while a number is typed (Ctrl+click).
#pragma once

namespace fb::ui {

template <class T>
class SliderPush {
public:
    // Once per frame, after the slider. `active`: it is held or typed into; `other`: the
    // setting it pushes. Returns that setting's value from before the drag.
    T Before(bool active, const T& other) {
        if (!m_active || m_other != &other) {   // no drag, or another profile's setting
            m_before = other;
            m_other = &other;
        }
        m_active = active;
        return m_before;
    }

private:
    T        m_before{};
    const T* m_other = nullptr;
    bool     m_active = false;
};

}  // namespace fb::ui
