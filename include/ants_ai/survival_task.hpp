#pragma once

#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai {

class SurvivalTask {
public:
    void step(TaskContext& context, const Tactics& tactics);
    void veto(TaskContext& context) const;

private:
    struct Job {
        uint64_t evade_until{0};
        uint64_t retry{0};
        uint64_t hurt_until{0};
        bool healing{false};
        bool airborne{false};
        bool landing{false};
    };
    std::map<uint32_t, Job> jobs_;
};

}  // namespace ants::ai
