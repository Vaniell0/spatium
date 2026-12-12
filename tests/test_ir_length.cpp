// The length of a description read off -O0 IR (rsc/core/ir_length.hpp): what a person reformats, renames or comments
// does not move it, a body written twice counts twice, and a function seen in two modules counts once.

#include <rsc/core/ir_length.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace {

// a function of the project (file !3) with three instructions, a debug record and a label, and one of another project
const std::string module_a = R"(; ModuleID = 'a.cpp'
define linkonce_odr noundef double @_Z1fd(double noundef %x) #0 comdat !dbg !10 {
entry:
  %x.addr = alloca double, align 8
    #dbg_declare(ptr %x.addr, !20, !DIExpression(), !21)
  %0 = load double, ptr %x.addr, align 8, !dbg !22
  ret double %0, !dbg !23
}
define i32 @_Z1gv() #0 !dbg !11 {
entry:
  ret i32 0
}
!3 = !DIFile(filename: "include/spatium/core/x.hpp", directory: "/src")
!4 = !DIFile(filename: "/usr/include/c++/vector", directory: "/src")
!10 = distinct !DISubprogram(name: "f", linkageName: "_Z1fd", scope: !3, file: !3, line: 7, type: !5)
!11 = distinct !DISubprogram(name: "g", linkageName: "_Z1gv", scope: !4, file: !4, line: 9, type: !5)
)";

// the same function after a reformat and a rename of its locals: other line numbers, other metadata numbers, a comment
const std::string module_b = R"(define linkonce_odr noundef double @_Z1fd(double noundef %value) #1 comdat !dbg !40 {
start:
  ; read the argument back
  %value.addr = alloca double, align 8
    #dbg_declare(ptr %value.addr, !50, !DIExpression(), !51)
  %1 = load double, ptr %value.addr, align 8, !dbg !52
  ret double %1, !dbg !53
}
!30 = !DIFile(filename: "core/x.hpp", directory: "/src/include/spatium")
!40 = distinct !DISubprogram(name: "f", linkageName: "_Z1fd", scope: !30, file: !30, line: 31, type: !5)
)";

}  // namespace

TEST_CASE("ir length: names, comments and layout do not move it", "[rsc][energy]") {
    const auto a = rsc::ir::length_of(module_a, "include/spatium/"), b = rsc::ir::length_of(module_b, "include/spatium/");
    CHECK(a.functions == 1);   // g's file is another project's
    CHECK(a.instructions == 3);
    CHECK(b.functions == a.functions);
    CHECK(b.instructions == a.instructions);
}

TEST_CASE("ir length: a body written twice counts twice, a function in two modules once", "[rsc][energy]") {
    std::string twice = module_a;
    const std::string copy = R"(define linkonce_odr noundef double @_Z2f2d(double noundef %x) #0 comdat !dbg !12 {
entry:
  %x.addr = alloca double, align 8
  %0 = load double, ptr %x.addr, align 8
  ret double %0
}
!12 = distinct !DISubprogram(name: "f2", linkageName: "_Z2f2d", scope: !3, file: !3, line: 20, type: !5)
)";
    twice += copy;
    CHECK(rsc::ir::length_of(twice, "include/spatium/").instructions == 6);
    // the case it must fail: the same module read twice adds nothing
    rsc::ir::Length L;
    std::set<std::string> seen;
    std::istringstream one(module_a), two(module_a);
    rsc::ir::add_module(one, "include/spatium/", L, seen);
    rsc::ir::add_module(two, "include/spatium/", L, seen);
    CHECK(L.instructions == 3);
}

TEST_CASE("ir length: in bits, each instruction coded by its opcode", "[rsc][energy]") {
    // alloca, load, ret: three opcodes once each, log2 3 bits an instruction
    const auto a = rsc::ir::length_of(module_a, "include/spatium/");
    CHECK(a.opcodes == std::map<std::string, std::size_t>{{"alloca", 1}, {"load", 1}, {"ret", 1}});
    CHECK(std::abs(rsc::ir::bits(a) - 3 * std::log2(3.0)) < 1e-12);
    CHECK(rsc::ir::bits(rsc::ir::length_of(module_b, "include/spatium/")) == rsc::ir::bits(a));   // renamed, the same
    // a call's markers are not its opcode
    CHECK(rsc::ir::detail::opcode("  %3 = tail call double @f(double %2)") == "call");
    CHECK(rsc::ir::detail::opcode("  store double %x, ptr %x.addr, align 8") == "store");
    // who calls whom, by symbol: f calls nothing; a body that calls g has it among its callees
    CHECK(a.calls.at("_Z1fd").empty());
    const auto c = rsc::ir::length_of(module_a.substr(0, module_a.find("  ret double")) + "  %9 = call i32 @_Z1gv()\n" +
                                      module_a.substr(module_a.find("  ret double")), "include/spatium/");
    CHECK(c.calls.at("_Z1fd") == std::set<std::string>{"_Z1gv"});
    // the case it must fail: three more instructions of one opcode are fewer bits apiece but more in all
    const std::string more = module_a.substr(0, module_a.find("  ret double")) + "  %1 = load double, ptr %x.addr, align 8\n"
        "  %2 = load double, ptr %x.addr, align 8\n  %3 = load double, ptr %x.addr, align 8\n" + module_a.substr(module_a.find("  ret double"));
    const auto m = rsc::ir::length_of(more, "include/spatium/");
    CHECK(m.instructions == 6);
    CHECK(rsc::ir::bits(m) / 6 < rsc::ir::bits(a) / 3);
    CHECK(rsc::ir::bits(m) > rsc::ir::bits(a));
}
