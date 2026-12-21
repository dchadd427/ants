#pragma once

#ifdef _WIN32
#include "print_screen_press.hpp"
#include <atomic>
#include <windows.h>
#if __has_include(<SDL_syswm.h>)
#include <SDL_syswm.h>
#else
#include <SDL2/SDL_syswm.h>
#endif

namespace ants::app {

// WH_KEYBOARD_LL calls back on the installing thread while SDL pumps messages.
// Keep the callback free of SDL, rendering and file I/O.
class PrintScreenHook {
public:
    explicit PrintScreenHook(SDL_Window* window) {
        if (!window) return;
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) return;
        hwnd_ = info.info.win.window;
        hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard, GetModuleHandleW(nullptr), 0);
        if (hook_) active_ = this;
        else SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Print Screen hook unavailable, using SDL");
    }

    ~PrintScreenHook() {
        if (hook_) {
            active_ = nullptr;
            UnhookWindowsHookEx(hook_);
        }
    }

    PrintScreenHook(const PrintScreenHook&) = delete;
    PrintScreenHook& operator=(const PrintScreenHook&) = delete;

    static bool installed() { return active_ != nullptr; }
    static unsigned take_requests() {
        return active_ ? active_->pending_.exchange(0, std::memory_order_relaxed) : 0u;
    }

private:
    static LRESULT CALLBACK keyboard(int code, WPARAM message, LPARAM data) {
        if (code != HC_ACTION || !active_) return CallNextHookEx(nullptr, code, message, data);
        const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        if (key.vkCode != VK_SNAPSHOT) return CallNextHookEx(nullptr, code, message, data);

        const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        if (!down && message != WM_KEYUP && message != WM_SYSKEYUP)
            return CallNextHookEx(nullptr, code, message, data);
        const bool foreground = GetForegroundWindow() == active_->hwnd_;
        const bool modified = foreground && down &&
            ((key.flags & LLKHF_ALTDOWN) != 0 || GetAsyncKeyState(VK_CONTROL) < 0 ||
             GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0);
        const auto action = active_->press_.handle(down, foreground, modified);
        if (action == PrintScreenPress::Action::Pass) return CallNextHookEx(nullptr, code, message, data);
        if (action == PrintScreenPress::Action::Capture)
            active_->pending_.fetch_add(1u, std::memory_order_relaxed);
        return 1; // Windows can open Snipping Tool on release.
    }

    inline static thread_local PrintScreenHook* active_ = nullptr;
    HWND hwnd_{};
    HHOOK hook_{};
    PrintScreenPress press_;
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    std::atomic<unsigned> pending_{0};
};

} // namespace ants::app
#endif
