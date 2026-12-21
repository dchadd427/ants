#pragma once

#include "test_assert.hpp"
#include <string>

namespace gl3d_smoke {

inline int g_test_count = 0;
inline int g_test_failures = 0;
inline int g_assert_count = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    ++g_test_count;
    const int before = g_test_failures;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

void run_cpu_tests(const std::string& models_dir);

}  // namespace gl3d_smoke
