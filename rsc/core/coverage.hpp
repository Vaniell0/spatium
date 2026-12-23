// SPDX-License-Identifier: BUSL-1.1
// What a run reaches of a project's code, measured two ways, and what that says of a change. Knows nothing of any
// library: the project builds itself instrumented and hands the output here.
//
// - `Keeper`: the points a -fsanitize-coverage=trace-pc build reaches, kept as a fuzzer keeps its corpus. A body runs
//   in a forked child, so one that crashes or hangs is a verdict, not the end of the run; the points it reached that
//   no body before it did come back through a pipe. The project's binary defines the hook and calls `hit`:
//       extern "C" void __sanitizer_cov_trace_pc() { rsc::coverage::hit(__builtin_return_address(0)); }
//   `admit` keeps points measured outside the same way (a separate binary read back by gcov, `points_of`).
// - `read_gcov`: the lines a --coverage build executed, per source file, from `gcov --json-format --stdout`;
//   a file may be cut to some of its functions (a helper file of which one family counts).
// - `reach`: a change's lines (`git diff -U0`, the new side) against the lines a check executed. A check that reports
//   no change is worth that only on the changed lines it ran: the rest are unchecked, not clean.
#pragma once

#include "graph.hpp"   // its JSON reader

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace rsc::coverage {

// ── trace-pc ───────────────────────────────────────────────────

namespace detail {
inline std::unordered_set<std::uintptr_t>*& seen() { static std::unordered_set<std::uintptr_t>* p = nullptr; return p; }
inline std::vector<std::uintptr_t>*& fresh() { static std::vector<std::uintptr_t>* p = nullptr; return p; }
}  // namespace detail

// Called from the binary's __sanitizer_cov_trace_pc; a point counts only while a Keeper runs a body.
inline void hit(const void* pc) {
    auto* s = detail::seen();
    if (s && s->insert(reinterpret_cast<std::uintptr_t>(pc)).second) detail::fresh()->push_back(reinterpret_cast<std::uintptr_t>(pc));
}

enum class Ran { Ok, Failed, Crashed, Hung };

struct Outcome {
    Ran ran = Ran::Ok;
    std::size_t fresh = 0;   // points reached that no body before it reached
    bool kept() const { return ran == Ran::Ok && fresh > 0; }
};

// While it lives, `hit` records into `seen` and lists the points new to it in `fresh`; the one before is put back.
class Recording {
public:
    Recording(std::unordered_set<std::uintptr_t>& seen, std::vector<std::uintptr_t>& fresh)
        : seen_(detail::seen()), fresh_(detail::fresh()) {
        detail::seen() = &seen, detail::fresh() = &fresh;
    }
    ~Recording() { detail::seen() = seen_, detail::fresh() = fresh_; }
    Recording(const Recording&) = delete;
    Recording& operator=(const Recording&) = delete;

private:
    std::unordered_set<std::uintptr_t>* seen_;
    std::vector<std::uintptr_t>* fresh_;
};

class Keeper {
public:
    // A body that is not Ok adds nothing: what a crash reached is not kept, as a fuzzer does not grow its corpus by it.
    // `seconds` is the child's alarm; 0 for none. The body's return is the child's exit code (0 is Ok).
    Outcome run(const std::function<int()>& body, unsigned seconds = 5) {
        int fd[2];
        if (pipe(fd)) throw std::runtime_error("coverage: pipe");
        std::fflush(nullptr);
        const pid_t pid = fork();
        if (pid < 0) throw std::runtime_error("coverage: fork");
        if (pid == 0) {
            close(fd[0]);
            std::vector<std::uintptr_t> got;
            int rc;
            {
                const auto r = record(got);
                if (seconds) alarm(seconds);
                rc = body();
            }
            const auto* p = reinterpret_cast<const char*>(got.data());
            for (std::size_t left = got.size() * sizeof got[0]; left;) {
                const ssize_t w = write(fd[1], p, left);
                if (w <= 0) _exit(3);
                p += w, left -= std::size_t(w);
            }
            // exit, not _exit, when RSC_COVERAGE is set: a --coverage build writes its counters at exit
            if (std::getenv("RSC_COVERAGE")) std::exit(rc);
            _exit(rc);
        }
        close(fd[1]);
        std::vector<std::uintptr_t> pcs;
        std::uintptr_t buf[512];
        std::string tail;   // a read may end inside a point
        for (ssize_t r; (r = read(fd[0], buf, sizeof buf)) > 0;) {
            tail.append(reinterpret_cast<const char*>(buf), std::size_t(r));
            const std::size_t whole = tail.size() / sizeof(std::uintptr_t);
            const auto* q = reinterpret_cast<const std::uintptr_t*>(tail.data());
            pcs.insert(pcs.end(), q, q + whole);
            tail.erase(0, whole * sizeof(std::uintptr_t));
        }
        close(fd[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        Ran ran = Ran::Ok;
        if (WIFSIGNALED(status)) ran = WTERMSIG(status) == SIGALRM ? Ran::Hung : Ran::Crashed;
        else if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) ran = Ran::Failed;
        return admit(ran, pcs);
    }

    // The same rule for points measured outside: a separate binary run per input and read back by gcov (a point a
    // file and line, `point_of`), or any other counter. Points of a run that is not Ok are not kept.
    template<class Points> Outcome admit(Ran ran, const Points& points) {
        Outcome o{ran, 0};
        if (ran != Ran::Ok) return o;
        for (auto p : points) o.fresh += seen_.insert(std::uintptr_t(p)).second;
        return o;
    }

    // Recording against the points kept so far, for a child the caller forks itself (one child run over many inputs,
    // each reported back and `admit`ted by the parent).
    Recording record(std::vector<std::uintptr_t>& fresh) { return Recording(seen_, fresh); }

    std::size_t points() const { return seen_.size(); }

private:
    std::unordered_set<std::uintptr_t> seen_;
};

// ── gcov ───────────────────────────────────────────────────────

struct Lines {
    std::set<int> executed, executable;
};

// Per source file (as gcov names it), the executable and the executed lines, from the output of
// `gcov --json-format --stdout` (one JSON document a line). When `only` names functions for a file, only the lines
// inside those functions count there; a name matches when it contains the given text (a family: "XXH64").
inline std::map<std::string, Lines> read_gcov(std::string_view text,
                                              const std::map<std::string, std::vector<std::string>>& only = {}) {
    std::map<std::string, Lines> out;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        const auto doc = json::parse(line);
        if (!doc) throw std::runtime_error("coverage: " + doc.error());
        const auto* files = doc->get("files");
        if (!files || !files->is_array()) continue;
        for (const auto& f : files->array()) {
            const auto* name = f.get("file");
            if (!name || !name->is_string()) continue;
            std::vector<std::pair<int, int>> ranges;
            const auto cut = only.find(name->string());
            if (cut != only.end())
                if (const auto* fns = f.get("functions"); fns && fns->is_array())
                    for (const auto& fn : fns->array()) {
                        const auto* n = fn.get("name");
                        const auto* a = fn.get("start_line");
                        const auto* b = fn.get("end_line");
                        if (!n || !a || !b) continue;
                        for (const auto& want : cut->second)
                            if (n->string().find(want) != std::string::npos) {
                                ranges.emplace_back(int(a->number()), int(b->number()));
                                break;
                            }
                    }
            Lines& L = out[name->string()];
            if (const auto* ls = f.get("lines"); ls && ls->is_array())
                for (const auto& l : ls->array()) {
                    const int at = int(l.get("line_number")->number());
                    if (cut != only.end()) {
                        bool in_range = false;
                        for (auto [a, b] : ranges) in_range |= a <= at && at <= b;
                        if (!in_range) continue;
                    }
                    L.executable.insert(at);
                    if (l.get("count")->number() > 0) L.executed.insert(at);
                }
        }
    }
    return out;
}

// A line of a file as one point for `Keeper::admit`: what a gcov-steered breaker keeps an input by.
inline std::uintptr_t point_of(const std::string& file, int line) {
    return std::hash<std::string>{}(file) * 0x9E3779B97F4A7C15ULL ^ std::uintptr_t(line);
}

inline std::vector<std::uintptr_t> points_of(const std::map<std::string, Lines>& measured) {
    std::vector<std::uintptr_t> out;
    for (const auto& [file, L] : measured)
        for (int l : L.executed) out.push_back(point_of(file, l));
    return out;
}

// ── reach of a change ──────────────────────────────────────────

// One hunk of `git diff -U0`: `old_count` lines from `old_start` became `count` lines from `start`. With a count of 0
// its start is the line before the gap: nothing stands there on that side.
struct Hunk { int old_start, old_count, start, count; };

// The hunks of a diff, per file of the new side, in order. A deleted file has no new side and is absent.
inline std::map<std::string, std::vector<Hunk>> hunks(std::string_view diff) {
    std::map<std::string, std::vector<Hunk>> out;
    static const std::regex hunk(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@)");
    std::string file;
    std::istringstream in{std::string(diff)};
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("+++ ", 0) == 0) {
            file = line.substr(4);
            if (file.rfind("b/", 0) == 0) file = file.substr(2);
            if (file == "/dev/null") file.clear();
            continue;
        }
        std::smatch m;
        if (file.empty() || !std::regex_search(line, m, hunk)) continue;
        const auto n = [&](int g) { return m[g].matched ? std::stoi(m[g]) : 1; };
        out[file].push_back({n(1), n(2), n(3), n(4)});
    }
    return out;
}

// The lines a change writes, per file of the new side. A removal writes none; it names the two lines of the new side it
// fell between, the code a check must run to run where the removed lines were -- else a removal in a file that also
// gains lines was lost, and a pure removal unchecked.
inline std::map<std::string, std::set<int>> changed_lines(std::string_view diff) {
    std::map<std::string, std::set<int>> out;
    for (const auto& [file, hs] : hunks(diff))
        for (const auto& h : hs) {
            auto& s = out[file];
            if (h.count == 0 && h.start > 0) s.insert(h.start);
            if (h.count == 0) s.insert(h.start + 1);
            for (int i = 0; i < h.count; ++i) s.insert(h.start + i);
        }
    return out;
}

// The lines of the old side a line of the new one stands for, by the file's hunks: the same line under its old number;
// for a rewritten line all its hunk replaced; for an added one the two lines it came between; and for a line beside a
// removal the removed ones too. What was measured on the old side is read by these, never by the new number.
inline std::set<int> before(const std::vector<Hunk>& hs, int line) {
    std::set<int> out;
    int shift = 0;
    for (const auto& h : hs) {
        const bool beside = h.count == 0 && (line == h.start || line == h.start + 1), inside = line >= h.start && line < h.start + h.count;
        if (beside || inside)
            for (int i = 0; i < h.old_count; ++i) out.insert(h.old_start + i);
        if (inside && h.old_count == 0) {
            if (h.old_start > 0) out.insert(h.old_start);
            out.insert(h.old_start + 1);
        }
        if (inside) return out;
        if (line < h.start + (h.count == 0)) break;
        shift += h.count - h.old_count;
    }
    out.insert(line - shift);
    return out;
}

enum class Checked { Yes, Partly, No, Nothing };   // Nothing: the change writes no executable line the check measures

struct Reach {
    std::size_t changed = 0;   // changed lines that are executable in the measured files
    std::size_t ran = 0;       // of them, executed by the check
    std::size_t removals = 0;  // files whose hunks only remove: no line to measure
    std::vector<std::pair<std::string, int>> unchecked;   // the changed executable lines the check never ran
    Checked verdict() const {
        if (changed == 0) return removals ? Checked::No : Checked::Nothing;
        if (ran == changed && !removals) return Checked::Yes;
        return ran ? Checked::Partly : Checked::No;
    }
};

// A changed file is matched to a measured one when either path ends with the other (gcov names files from the build
// directory, git from the root).
inline Reach reach(const std::map<std::string, std::set<int>>& changed, const std::map<std::string, Lines>& measured) {
    const auto ends = [](const std::string& a, const std::string& b) {
        return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0 &&
               (a.size() == b.size() || a[a.size() - b.size() - 1] == '/');
    };
    Reach r;
    for (const auto& [file, lines] : changed) {
        const Lines* m = nullptr;
        for (const auto& [name, L] : measured)
            if (ends(name, file) || ends(file, name)) { m = &L; break; }
        if (!m) continue;
        if (lines.empty()) { ++r.removals; continue; }
        for (int l : lines) {
            if (!m->executable.count(l)) continue;
            ++r.changed;
            if (m->executed.count(l)) ++r.ran;
            else r.unchecked.emplace_back(file, l);
        }
    }
    return r;
}

inline const char* name(Checked c) {
    switch (c) {
        case Checked::Yes: return "checked";
        case Checked::Partly: return "partly checked";
        case Checked::No: return "unchecked";
        case Checked::Nothing: return "nothing to check";
    }
    return "";
}

// ── the map from test cases to the lines each executes ───────────────────────────────────────────────────────
// Each case of a project's tests run alone on a --coverage build, and the lines it executed kept: what a change
// selects is every case that executes a line the change wrote, and what the change leaves to nobody is the lines it
// wrote that no case executes -- the targets of a search, not of the tests. Read from rows "unit<TAB>case<TAB>file<TAB>
// line", a file matched to a changed one as `reach` matches them (either path ends with the other).
struct TestMap {
    struct Case { std::string unit, name; };
    std::vector<Case> cases;
    std::map<std::string, std::map<int, std::vector<std::size_t>>> by_line;   // file -> line -> the cases executing it

    static TestMap read(std::istream& in) {
        TestMap m;
        std::map<std::pair<std::string, std::string>, std::size_t> index;
        for (std::string row; std::getline(in, row);) {
            std::size_t a = row.find('\t'), b = a == std::string::npos ? a : row.find('\t', a + 1),
                        c = b == std::string::npos ? b : row.find('\t', b + 1);
            if (c == std::string::npos) continue;
            const std::pair<std::string, std::string> key{row.substr(0, a), row.substr(a + 1, b - a - 1)};
            auto [it, fresh] = index.try_emplace(key, m.cases.size());
            if (fresh) m.cases.push_back({key.first, key.second});
            auto& cs = m.by_line[row.substr(b + 1, c - b - 1)][std::atoi(row.c_str() + c + 1)];
            if (cs.empty() || cs.back() != it->second) cs.push_back(it->second);
        }
        return m;
    }

    struct Selection {
        std::vector<std::size_t> cases;                          // indices into `cases`, each once, in map order
        std::size_t changed = 0, executed = 0;                   // changed lines in mapped files; of them, run by a case
        std::vector<std::pair<std::string, int>> to_nobody;      // changed lines in mapped files no case executes
        std::vector<std::string> unmapped;                       // changed files the map does not know: no verdict on them
    };

    // A changed line counts where its file is one the map knows; a line no case executes is a comment, a declaration or
    // code the tests never reach -- told apart by the file's executable lines when `executable` holds them. The map is
    // numbered by the tree it was built on: `since` holds the hunks from that tree to the changed one.
    Selection select(const std::map<std::string, std::set<int>>& changed, const std::map<std::string, std::vector<Hunk>>& since,
                     const std::map<std::string, Lines>& executable = {}) const {
        const auto ends = [](const std::string& a, const std::string& b) {
            return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0 &&
                   (a.size() == b.size() || a[a.size() - b.size() - 1] == '/');
        };
        Selection s;
        std::set<std::size_t> picked;
        for (const auto& [file, lines] : changed) {
            const std::map<int, std::vector<std::size_t>>* m = nullptr;
            for (const auto& [name, L] : by_line)
                if (ends(name, file) || ends(file, name)) { m = &L; break; }
            if (!m) { s.unmapped.push_back(file); continue; }
            const Lines* x = nullptr;
            for (const auto& [name, L] : executable)
                if (ends(name, file) || ends(file, name)) { x = &L; break; }
            const auto h = since.find(file);
            for (int l : lines) {
                bool ran = false, code = !x;
                for (int o : h == since.end() ? std::set<int>{l} : before(h->second, l)) {
                    code = code || x->executable.count(o);
                    const auto hit = m->find(o);
                    if (hit == m->end()) continue;
                    ran = true;
                    picked.insert(hit->second.begin(), hit->second.end());
                }
                s.changed += ran || code;
                s.executed += ran;
                if (!ran && code) s.to_nobody.emplace_back(file, l);
            }
        }
        s.cases.assign(picked.begin(), picked.end());
        return s;
    }
};

}  // namespace rsc::coverage
