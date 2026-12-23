// One meaning derived twice inside a function (rsc/core/ir_clamp.hpp): a name's length read from the disk, clamped to
// the buffer the name is read into, and the length as read handed on with that buffer -- the shape of two crashes of
// btrfs check's lowmem mode. The IR below is what clang -O0 and mem2reg make of it, cut to the lines that matter.

#include <rsc/core/ir_clamp.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace {

// read(buf, len) with len = min(name_len, 255) into char buf[255]; then hash(buf, name_len) and hash(buf, len)
std::string body(const std::string& hashed, const std::string& buffer = "[255 x i8]", const std::string& bound = "255") {
    return "define i32 @check(ptr %0) !dbg !10 {\n"
           "  %2 = alloca " + buffer + ", align 1\n"
           "  %3 = call zeroext i16 @name_len(ptr noundef %0), !dbg !11\n"
           "  %4 = zext i16 %3 to i32, !dbg !11\n"
           "  %5 = icmp ule i32 %4, " + bound + ", !dbg !12\n"
           "  br i1 %5, label %6, label %7\n"
           "6:\n  br label %8\n7:\n  br label %8\n"
           "8:\n"
           "  %len = phi i32 [ %4, %6 ], [ " + bound + ", %7 ], !dbg !12\n"
           "  %9 = getelementptr inbounds " + buffer + ", ptr %2, i64 0, i64 0, !dbg !13\n"
           "  %10 = zext i32 %len to i64, !dbg !13\n"
           "  call void @read(ptr noundef %0, ptr noundef %9, i64 noundef %10), !dbg !13\n"
           "  %11 = getelementptr inbounds " + buffer + ", ptr %2, i64 0, i64 0, !dbg !14\n"
           "  %12 = call i64 @hash(ptr noundef %11, i32 noundef " + hashed + "), !dbg !14\n"
           "  %13 = call i32 @account(i32 noundef %4), !dbg !15\n"
           "  ret i32 0\n"
           "}\n"
           "!11 = !DILocation(line: 1774, column: 3, scope: !10)\n"
           "!12 = !DILocation(line: 1775, column: 3, scope: !10)\n"
           "!13 = !DILocation(line: 1778, column: 3, scope: !10)\n"
           "!14 = !DILocation(line: 1833, column: 3, scope: !10)\n"
           "!15 = !DILocation(line: 1840, column: 3, scope: !10)\n";
}

}  // namespace

TEST_CASE("ir_clamp: a length clamped to a buffer and then handed on raw with it", "[rsc][ir_clamp]") {
    const auto f = rsc::ir_clamp::raw_after_clamp(body("%4"));
    REQUIRE(f.size() == 1);   // not `account`: the raw length with no buffer beside it is the disk's own meaning
    CHECK(f[0].function == "check");
    CHECK(f[0].callee == "hash");
    CHECK(f[0].line == 1833);
    CHECK(f[0].filled == "read");
    CHECK(f[0].filled_line == 1778);
    // a buffer one longer than the bound (room for the terminating zero) is the same meaning
    CHECK(rsc::ir_clamp::raw_after_clamp(body("%4", "[256 x i8]")).size() == 1);
}

TEST_CASE("ir_clamp: what it must not report", "[rsc][ir_clamp]") {
    // the fix: the clamped length handed on
    CHECK(rsc::ir_clamp::raw_after_clamp(body("%len")).empty());
    // a clamp to a bound that is not the buffer's size (a printer's precision) is another meaning
    CHECK(rsc::ir_clamp::raw_after_clamp(body("%4", "[4096 x i8]", "20")).empty());
    // nothing at all in a function with no clamp
    CHECK(rsc::ir_clamp::raw_after_clamp("define void @f() {\n  ret void\n}\n").empty());
}
