#pragma once

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace testutil {

struct TestFailure {
    std::string testName;
    int line = 0;
    std::string expr;
};

struct TestRegistry {
    using Fn = void(*)();
    struct Entry {
        const char* name;
        Fn fn;
    };

    std::vector<Entry> tests;
    std::vector<TestFailure> failures;
    const char* currentTest = "";

    static TestRegistry& Instance() {
        static TestRegistry reg;
        return reg;
    }

    int RunAll() {
        int passed = 0;
        for (const auto& t : tests) {
            currentTest = t.name;
            const size_t before = failures.size();
            t.fn();
            if (failures.size() == before) {
                ++passed;
                std::printf("[  PASS  ] %s\n", t.name);
            } else {
                std::printf("[  FAIL  ] %s\n", t.name);
            }
        }
        std::printf("\nSummary: %d/%zu passed, %zu failure(s)\n",
                    passed, tests.size(), failures.size());
        for (const auto& f : failures) {
            std::printf("  FAIL %s (line %d): %s\n", f.testName.c_str(), f.line, f.expr.c_str());
        }
        return failures.empty() ? 0 : 1;
    }
};

struct TestRegistrar {
    TestRegistrar(const char* name, TestRegistry::Fn fn) {
        TestRegistry::Instance().tests.push_back({name, fn});
    }
};

inline void RecordFailure(int line, const char* expr) {
    auto& reg = TestRegistry::Instance();
    reg.failures.push_back({reg.currentTest, line, expr});
}

} // namespace testutil

#define TEST_CASE(name)                                                         \
    static void TestFn_##name();                                                \
    static ::testutil::TestRegistrar TestReg_##name(#name, &TestFn_##name);     \
    static void TestFn_##name()

#define EXPECT_TRUE(cond)                                                       \
    do {                                                                        \
        if (!(cond)) {                                                          \
            ::testutil::RecordFailure(__LINE__, #cond);                         \
        }                                                                       \
    } while (0)

#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

#define EXPECT_EQ(a, b)                                                         \
    do {                                                                        \
        if (!((a) == (b))) {                                                    \
            ::testutil::RecordFailure(__LINE__, #a " == " #b);                  \
        }                                                                       \
    } while (0)

#define EXPECT_NEAR(a, b, eps)                                                  \
    do {                                                                        \
        if (std::fabs((a) - (b)) > (eps)) {                                     \
            ::testutil::RecordFailure(__LINE__, "|" #a " - " #b "| <= " #eps);  \
        }                                                                       \
    } while (0)
