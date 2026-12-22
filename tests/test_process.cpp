// rsc/core/process.hpp: a command run with its output and its exit, killed at its deadline.
#include <rsc/core/process.hpp>

#include <catch2/catch_test_macros.hpp>

namespace pr = rsc::process;

TEST_CASE("process: the output and the exit of a command", "[rsc][process]") {
    const auto o = pr::run("echo out; echo err >&2; exit 3", ".", 10);
    CHECK(o.code == 3);
    CHECK_FALSE(o.timed_out);
    CHECK(o.text.find("out") != std::string::npos);
    CHECK(o.text.find("err") != std::string::npos);
}

TEST_CASE("process: a command past its deadline is killed and says so", "[rsc][process]") {
    const auto o = pr::run("sleep 30", ".", 0.5);
    CHECK(o.timed_out);
    CHECK(o.seconds < 5);
}

TEST_CASE("process: a descendant holding the output past the deadline does not hold the caller", "[rsc][process]") {
    // the shell exits at once; the sleep it leaves behind keeps the pipe open
    const auto o = pr::run("sleep 30 & echo started", ".", 0.5);
    CHECK(o.timed_out);
    CHECK(o.seconds < 5);
    CHECK(o.text.find("started") != std::string::npos);
}
