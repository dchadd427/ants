#pragma once

namespace ants::app {

struct PrintScreenPress {
    enum class Action { Pass, Capture, Swallow };

    Action handle(bool down, bool foreground, bool modified) {
        if (!down) {
            const bool owned = held;
            held = false; // A background release must also rearm the next press.
            return foreground && owned ? Action::Swallow : Action::Pass;
        }
        if (!foreground || modified) return Action::Pass;
        if (held) return Action::Swallow;
        held = true;
        return Action::Capture;
    }

private:
    bool held = false;
};

} // namespace ants::app
