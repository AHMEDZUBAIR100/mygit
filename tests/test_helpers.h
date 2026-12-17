#ifndef MYGIT_TEST_HELPERS_H
#define MYGIT_TEST_HELPERS_H

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace mygit_test {

class TempDir {
public:
    explicit TempDir(const std::string& prefix = "mygit_test_") {
        static std::atomic<unsigned long long> counter{0};
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        const unsigned long long seq = ++counter;
        path_ = std::filesystem::temp_directory_path() /
                (prefix + std::to_string(now) + "_" + std::to_string(seq));
        std::filesystem::create_directories(path_);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

struct TestFailure : public std::runtime_error {
    explicit TestFailure(const std::string& msg) : std::runtime_error(msg) {}
};

inline void checkTrue(bool condition, const char* expr, const char* file, int line) {
    if (!condition) {
        std::ostringstream oss;
        oss << file << ":" << line << ": assertion failed: " << expr;
        throw TestFailure(oss.str());
    }
}

template <typename A, typename B>
inline void checkEqual(const A& actual,
                       const B& expected,
                       const char* actualExpr,
                       const char* expectedExpr,
                       const char* file,
                       int line) {
    if (!(actual == expected)) {
        std::ostringstream oss;
        oss << file << ":" << line << ": equality failed (" << actualExpr << " == "
            << expectedExpr << "): actual='" << actual << "', expected='" << expected << "'";
        throw TestFailure(oss.str());
    }
}

}  // namespace mygit_test

#define ASSERT_TRUE(cond) ::mygit_test::checkTrue(static_cast<bool>(cond), #cond, __FILE__, __LINE__)
#define ASSERT_FALSE(cond) ::mygit_test::checkTrue(!static_cast<bool>(cond), "!" #cond, __FILE__, __LINE__)
#define ASSERT_EQ(actual, expected) \
    ::mygit_test::checkEqual((actual), (expected), #actual, #expected, __FILE__, __LINE__)

#endif  // MYGIT_TEST_HELPERS_H
