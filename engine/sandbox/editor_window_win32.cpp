// SPDX-License-Identifier: AGPL-3.0-or-later

// Editor windows under Windows.

#include "editor_window.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace evenflow::sandbox {

namespace {

constexpr wchar_t class_name[] = L"EvenflowPluginEditor";

std::wstring wide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int size = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(std::max(length, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), length);
    return result;
}

class Win32Window final : public EditorWindow {
public:
    Win32Window(WindowSize size, const std::string& title) : size_(size)
    {
        const SIZE outer = outer_size(size);
        window_ = CreateWindowExW(0, class_name, wide(title).c_str(), fixed_style, CW_USEDEFAULT,
                                  CW_USEDEFAULT, outer.cx, outer.cy, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
        if (window_ == nullptr) {
            throw std::runtime_error("cannot make a window for the editor");
        }
        SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    }

    ~Win32Window() override
    {
        SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
        DestroyWindow(window_);
    }

    [[nodiscard]] std::uintptr_t handle() const override
    {
        return reinterpret_cast<std::uintptr_t>(window_);
    }

    void set_title(const std::string& title) override
    {
        SetWindowTextW(window_, wide(title).c_str());
    }

    void resize(WindowSize size) override
    {
        size_ = size;
        const SIZE outer = outer_size(size);
        SetWindowPos(window_, nullptr, 0, 0, outer.cx, outer.cy,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        new_size_.reset();
    }

    void set_resizable(bool resizable) override
    {
        SetWindowLongPtrW(window_, GWL_STYLE,
                          static_cast<LONG_PTR>(resizable ? sizable_style : fixed_style)
                              | (GetWindowLongPtrW(window_, GWL_STYLE) & WS_VISIBLE));
        const SIZE outer = outer_size(size_);
        SetWindowPos(window_, nullptr, 0, 0, outer.cx, outer.cy,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        new_size_.reset();
    }

    void show() override
    {
        ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window_);
        BringWindowToTop(window_);
    }

    void hide() override { ShowWindow(window_, SW_HIDE); }

    [[nodiscard]] bool take_close() override { return std::exchange(close_, false); }
    [[nodiscard]] std::optional<WindowSize> take_size() override
    {
        return std::exchange(new_size_, std::nullopt);
    }

    static LRESULT CALLBACK handle_message(HWND window, UINT message, WPARAM w, LPARAM l)
    {
        auto* const self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self != nullptr) {
            switch (message) {
            case WM_CLOSE:
                self->close_ = true;
                return 0;
            case WM_SIZE:
                if (w != SIZE_MINIMIZED) {
                    const WindowSize size{LOWORD(l), HIWORD(l)};
                    if (size != self->size_) {
                        self->size_ = size;
                        self->new_size_ = size;
                    }
                }
                return 0;
            case WM_SETFOCUS:
                // The keyboard is for the plugin's own window.
                if (HWND child = GetWindow(window, GW_CHILD); child != nullptr) {
                    SetFocus(child);
                }
                return 0;
            default:
                break;
            }
        }
        return DefWindowProcW(window, message, w, l);
    }

private:
    static constexpr DWORD fixed_style =
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    static constexpr DWORD sizable_style = fixed_style | WS_THICKFRAME | WS_MAXIMIZEBOX;

    // The whole window's, for this inside.
    [[nodiscard]] SIZE outer_size(WindowSize size) const
    {
        RECT area{0, 0, static_cast<LONG>(size.width), static_cast<LONG>(size.height)};
        const DWORD style = window_ != nullptr
                                ? static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE))
                                : fixed_style;
        const UINT dpi = window_ != nullptr ? GetDpiForWindow(window_) : GetDpiForSystem();
        AdjustWindowRectExForDpi(&area, style, FALSE, 0, dpi);
        return {area.right - area.left, area.bottom - area.top};
    }

    HWND window_ = nullptr;
    WindowSize size_;
    bool close_ = false;
    std::optional<WindowSize> new_size_;
};

class Win32System final : public WindowSystem {
public:
    explicit Win32System(std::function<void()> tick)
    {
        // Plugins draw in real pixels.
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSEXW type{};
        type.cbSize = sizeof type;
        type.lpfnWndProc = &Win32Window::handle_message;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // the arrow
        type.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        type.lpszClassName = class_name;
        RegisterClassExW(&type);
        current_tick() = std::move(tick);
    }

    ~Win32System() override
    {
        if (timer_ != 0) {
            KillTimer(nullptr, timer_);
        }
        current_tick() = nullptr;
    }

    std::unique_ptr<EditorWindow> make(WindowSize size, const std::string& title,
                                       std::uint64_t) override
    {
        if (timer_ == 0) {
            // Whatever loop handles messages, a menu's say, calls it.
            timer_ = SetTimer(nullptr, 0, 10, [](HWND, UINT, UINT_PTR, DWORD) {
                if (const auto& tick = current_tick()) {
                    tick();
                }
            });
        }
        return std::make_unique<Win32Window>(size, title);
    }

    double scale() override { return static_cast<double>(GetDpiForSystem()) / 96.0; }

    void pump() override
    {
        MSG message;
        // No more than a few, so that one that always comes again holds up nothing.
        for (int n = 0; n < 200 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++n) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

private:
    // A timer's callback is given no pointer. There is one system in the process.
    static std::function<void()>& current_tick()
    {
        static std::function<void()> tick;
        return tick;
    }

    UINT_PTR timer_ = 0;
};

} // namespace

std::unique_ptr<WindowSystem> make_window_system(std::function<void()> tick)
{
    return std::make_unique<Win32System>(std::move(tick));
}

} // namespace evenflow::sandbox
