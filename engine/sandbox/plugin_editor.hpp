// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A plugin's own editor, open in a window of its own (PLG-30). EditorView is what
// differs between the formats; PluginEditor puts one in a window and keeps the two
// in step. Main thread only.

#include "editor_window.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace evenflow::sandbox {

// The editor as the plugin's format has it. Destroying it takes it out of its window
// and ends it.
class EditorView {
public:
    EditorView() = default;
    EditorView(const EditorView&) = delete;
    EditorView& operator=(const EditorView&) = delete;
    virtual ~EditorView() = default;

    // The size it wants, before it is in a window.
    [[nodiscard]] virtual WindowSize size() = 0;
    [[nodiscard]] virtual bool resizable() = 0;
    // Puts it into `window`, which outlives it. From here on it may resize that.
    // Throws std::runtime_error if it will not go.
    virtual void attach(EditorWindow& window) = 0;
    // The size nearest to `wanted` that it can have.
    [[nodiscard]] virtual WindowSize fit(WindowSize wanted) = 0;
    // The window has this size now.
    virtual void resized(WindowSize size) = 0;
    virtual void shown(bool visible) = 0;
    // Now and then: what it asked for on another thread.
    virtual void follow() {}

    // Some plugins only have a window of their own making. It is then in no window of
    // ours, and of the above only shown() and follow() are called.
    [[nodiscard]] virtual bool has_own_window() const { return false; }
    virtual void set_title(const std::string&) {}
    // The user closed that window, or the plugin wants its editor closed.
    [[nodiscard]] virtual bool closed() const { return false; }
};

class PluginEditor {
public:
    // Opens `view`, not shown yet. `owner` is as in WindowSystem::make(). Throws
    // std::runtime_error.
    PluginEditor(WindowSystem& system, std::unique_ptr<EditorView> view, const std::string& title,
                 std::uint64_t owner)
        : view_(std::move(view))
    {
        if (view_->has_own_window()) {
            view_->set_title(title);
            return;
        }
        window_ = system.make(view_->size(), title, owner);
        try {
            view_->attach(*window_);
        } catch (...) {
            view_.reset(); // before its window
            throw;
        }
        resizable_ = view_->resizable();
        window_->set_resizable(resizable_);
    }
    ~PluginEditor()
    {
        if (view_ != nullptr && visible_) {
            view_->shown(false);
        }
        view_.reset(); // before its window
    }
    PluginEditor(const PluginEditor&) = delete;
    PluginEditor& operator=(const PluginEditor&) = delete;

    void set_title(const std::string& title)
    {
        if (window_ != nullptr) {
            window_->set_title(title);
        } else {
            view_->set_title(title);
        }
    }

    [[nodiscard]] bool visible() const noexcept { return visible_; }

    // Shows it, in front of other windows.
    void show()
    {
        if (window_ != nullptr) {
            window_->show();
        }
        if (!std::exchange(visible_, true) || window_ == nullptr) {
            view_->shown(true);
        }
    }

    void hide()
    {
        if (!std::exchange(visible_, false)) {
            return;
        }
        view_->shown(false);
        if (window_ != nullptr) {
            window_->hide();
        }
    }

    // Follows what the user did to the window.
    void follow()
    {
        view_->follow();
        if (window_ == nullptr) {
            return;
        }
        const std::optional<WindowSize> size = window_->take_size();
        if (!size || !resizable_) {
            return;
        }
        const WindowSize fits = view_->fit(*size);
        if (fits != *size) {
            window_->resize(fits);
        }
        view_->resized(fits);
    }

    // Whether it is to be closed.
    [[nodiscard]] bool take_close()
    {
        return (window_ != nullptr && window_->take_close()) || view_->closed();
    }

private:
    std::unique_ptr<EditorWindow> window_; // null if the plugin has its own
    std::unique_ptr<EditorView> view_;
    bool resizable_ = false;
    bool visible_ = false;
};

} // namespace evenflow::sandbox
