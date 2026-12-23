// What the documentation names is in the tree.
//
//   docs_check ROOT                    fail on a name the docs use that the tree does not have
//   docs_check ROOT --update-baseline  rewrite the baseline of known stale names, keeping only the ones still stale
//   docs_check ROOT --layout           fail if CLAUDE.md's Directory layout leaves out a directory of include/spatium/
//
// A document is every Markdown file of the tree. What it can be held to:
//
//   a file     a word with a source extension, anywhere in a line: it exists as written from the root, from
//              include/spatium/, or from the document's own directory; a glob matches at least one file; a bare
//              file name names exactly one file of the tree (two of that name: give the path)
//   a folder   a backticked path ending in `/`: it exists, from the same three places
//   a name     a backticked identifier, `ns::name`, `name<...>` or `name()`, outside code fences: its last part is an
//              identifier of the code -- comments taken out, so a name that lives only in a comment is not one
//
// A name the docs may use with nothing behind it -- a deletion recorded, a proposal, a build output, another
// project's, a notation -- is in docs/doc-names.tsv with its reason (`name<TAB>reason[<TAB>scope]`): a record may name
// what was removed, a living page only where the scope names it, or `anywhere`. A name that is stale and
// not yet rewritten is a line `stale<TAB>document<TAB>name` there: the check fails on a stale name that is not
// listed, and says which listed ones resolve now, so the list only shrinks.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using std::string;

namespace {

string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool skipped_dir(const fs::path& rel) {
    const string first = rel.begin()->string();
    if (first.starts_with("build") || first == ".git" || first == ".direnv" || first == "result") return true;
    for (const auto& part : rel)
        if (part == "__pycache__" || part == "node_modules") return true;
    return false;
}

// vendored or generated: it exists for a reference, but its words are not the code's
bool foreign(const fs::path& rel) {
    const string s = rel.generic_string();
    if (s.starts_with("site/pkg/")) return true;
    for (const auto& part : rel)
        if (part == "vendor") return true;
    return false;
}

struct Tree {
    std::set<string> files, dirs;                 // relative, generic form
    std::map<string, std::vector<string>> named;  // file name -> its paths
    std::set<string> identifiers;                 // of the code, comments out
    std::vector<string> documents;
};

const std::set<string> extensions{".cpp", ".hpp", ".cu", ".cuh", ".cppm", ".py", ".md", ".ts", ".mjs", ".sh", ".cmake"};

// C-family comments out, strings kept: a table of names is code
string without_c_comments(const string& t) {
    string out;
    for (std::size_t i = 0; i < t.size();) {
        if (t[i] == '"') {
            const std::size_t start = i++;
            while (i < t.size() && t[i] != '"' && t[i] != '\n') i += t[i] == '\\' ? 2 : 1;
            out += t.substr(start, std::min(i + 1, t.size()) - start);
            ++i;
        } else if (t.compare(i, 2, "//") == 0) {
            while (i < t.size() && t[i] != '\n') ++i;
        } else if (t.compare(i, 2, "/*") == 0) {
            const auto e = t.find("*/", i + 2);
            i = e == string::npos ? t.size() : e + 2;
        } else out += t[i++];
    }
    return out;
}

// `#` comments out, line by line, where `#` starts the line or follows a space
string without_hash_comments(const string& t) {
    string out;
    std::istringstream in(t);
    for (string l; std::getline(in, l);) {
        for (std::size_t k = 0; k < l.size(); ++k)
            if (l[k] == '#' && (k == 0 || l[k - 1] == ' ' || l[k - 1] == '\t')) {
                l.resize(k);
                break;
            }
        out += l + "\n";
    }
    return out;
}

Tree walk(const fs::path& root) {
    Tree t;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied); it != fs::recursive_directory_iterator(); ++it) {
        const fs::path rel = fs::relative(it->path(), root);
        if (skipped_dir(rel)) {
            if (it->is_directory()) it.disable_recursion_pending();
            continue;
        }
        const string r = rel.generic_string();
        if (it->is_directory()) {
            t.dirs.insert(r);
            continue;
        }
        if (!it->is_regular_file()) continue;
        t.files.insert(r);
        t.named[rel.filename().string()].push_back(r);
        const string ext = rel.extension().string();
        if (ext == ".md") {
            if (!foreign(rel)) t.documents.push_back(r);
            continue;
        }
        if (foreign(rel)) continue;
        string code;
        if (ext == ".hpp" || ext == ".cpp" || ext == ".cppm" || ext == ".h" || ext == ".cu" || ext == ".ts" || ext == ".mjs" || ext == ".js" ||
            ext == ".glsl" || ext == ".css")
            code = without_c_comments(read(it->path()));
        else if (ext == ".py" || ext == ".sh" || ext == ".cmake" || ext == ".nix" || ext == ".yml" || ext == ".yaml" || ext == ".in" ||
                 rel.filename() == "CMakeLists.txt")
            code = without_hash_comments(read(it->path()));
        else if (ext == ".json" || ext == ".html" || ext == ".txt" || ext == ".tsv")
            code = read(it->path());
        if (rel.filename() == "doc-names.tsv") code.clear();   // the exemptions are not the code
        for (std::size_t i = 0; i < code.size();) {
            if (std::isalpha(static_cast<unsigned char>(code[i])) || code[i] == '_') {
                const std::size_t s = i;
                while (i < code.size() && (std::isalnum(static_cast<unsigned char>(code[i])) || code[i] == '_')) ++i;
                t.identifiers.insert(code.substr(s, i - s));
            } else if (std::isdigit(static_cast<unsigned char>(code[i]))) {
                while (i < code.size() && (std::isalnum(static_cast<unsigned char>(code[i])) || code[i] == '_')) ++i;
            } else ++i;
        }
    }
    std::ranges::sort(t.documents);
    return t;
}

// a shell glob over one path, `*` and `?` not crossing `/`
bool glob_match(const char* p, const char* s) {
    if (!*p) return !*s;
    if (*p == '*') {
        for (const char* k = s;; ++k) {
            if (glob_match(p + 1, k)) return true;
            if (!*k || *k == '/') return false;
        }
    }
    if (*s && *s != '/' ? (*p == '?' || *p == *s) : (*p == *s && *s)) return glob_match(p + 1, s + 1);
    return false;
}

struct Finding {
    string doc;
    int line;
    string token, why;
};

std::vector<Finding> check(const fs::path& root, const Tree& t) {
    std::vector<Finding> out;
    static const std::regex file_token(R"((?:^|[^\w./*?-])((?:[\w.*?-]+/)*[\w.*?-]+(\.cpp|\.hpp|\.cu|\.cuh|\.cppm|\.py|\.md|\.ts|\.mjs|\.sh|\.cmake))(?!\w))");
    static const std::regex name_span(R"(^(?:\w+::)*~?([A-Za-z_]\w*)(?:<[^`]*>)?(?:\(\))?$)");
    static const std::regex folder_span(R"(^[\w.-]+(?:/[\w.-]+)*/$)");
    for (const string& doc : t.documents) {
        const string dir = fs::path(doc).parent_path().generic_string();
        // "" where it resolves, else why not
        auto resolves = [&](string path, bool folder) -> string {
            if (folder && path.ends_with("/")) path.pop_back();
            const auto& set = folder ? t.dirs : t.files;
            for (const string& base : {string(), string("include/"), string("include/spatium/"), dir.empty() ? string() : dir + "/"})
                if (set.contains(fs::path(base + path).lexically_normal().generic_string())) return "";
            std::size_t ends = 0;
            for (const auto& f : set) ends += f.ends_with("/" + path);
            if (ends == 1) return "";
            return ends ? "ends " + std::to_string(ends) + " paths: give the whole path" : folder ? "no such folder" : "no such file";
        };
        std::istringstream in(read(root / doc));   // from the root, wherever the check runs
        bool fence = false;
        int line_no = 0;
        for (string line; std::getline(in, line);) {
            ++line_no;
            if (line.starts_with("```")) {
                fence = !fence;
                continue;
            }
            // files, anywhere in the line
            for (std::sregex_iterator m(line.begin(), line.end(), file_token), e; m != e; ++m) {
                const string tok = (*m)[1];
                const auto at = static_cast<std::size_t>((*m).position(1));
                const auto word = line.rfind(' ', at);
                if (line.substr(word == string::npos ? 0 : word, at - (word == string::npos ? 0 : word)).find("://") != string::npos) continue;
                const bool glob = tok.find_first_of("*?") != string::npos;
                if (glob) {
                    bool any = false;
                    for (const auto& f : t.files)   // anchored at the root or after any folder of the path
                        for (std::size_t k = 0; !any && k != string::npos; k = f.find('/', k + 1))
                            any = glob_match(tok.c_str(), f.c_str() + (k ? k + 1 : 0));
                    if (!any) out.push_back({doc, line_no, tok, "a glob that matches no file"});
                } else if (tok.find('/') != string::npos) {
                    if (const string why = resolves(tok, false); !why.empty()) out.push_back({doc, line_no, tok, why});
                } else {
                    const auto it = t.named.find(tok);
                    if (it == t.named.end()) out.push_back({doc, line_no, tok, "no such file"});
                    else if (it->second.size() > 1) out.push_back({doc, line_no, tok, "names " + std::to_string(it->second.size()) + " files: give the path"});
                }
            }
            if (fence) continue;
            // folders and names, in backticks
            for (std::size_t a = line.find('`'); a != string::npos;) {
                const std::size_t b = line.find('`', a + 1);
                if (b == string::npos) break;
                const string span = line.substr(a + 1, b - a - 1);
                std::smatch m;
                if (std::regex_match(span, folder_span)) {
                    if (const string why = resolves(span, true); !why.empty()) out.push_back({doc, line_no, span, why});
                } else if (std::regex_match(span, m, name_span) && !t.identifiers.contains(m[1].str()) &&
                           !std::regex_match(span, std::regex(R"([0-9a-f]{7,40})")))
                    out.push_back({doc, line_no, span, "names nothing in the code"});
                a = line.find('`', b + 1);
            }
        }
    }
    return out;
}

// A record -- a roadmap entry, the history area, an audit's findings -- may name what was removed: that is what it
// records. A living page may not, unless the reason names that page.
bool is_record(const string& doc) {
    return (doc.starts_with("docs/roadmap/") && !doc.ends_with("/README.md")) || doc.starts_with("docs/roadmap/history/") ||
           doc.starts_with("docs/findings-");
}

struct Reason {
    string why, scope;   // scope: empty for the records, `anywhere`, or pages separated by commas beside the records
    bool applies(const string& doc) const {
        if (scope == "anywhere" || is_record(doc)) return true;
        for (std::size_t s = 0, k; s <= scope.size(); s = k + 1) {
            k = scope.find(',', s);
            if (k == string::npos) k = scope.size();
            if (scope.substr(s, k - s) == doc) return true;
        }
        return false;
    }
};

struct Names {
    std::map<string, Reason> reasons;          // name -> why it may be used with nothing behind it, and where
    std::set<std::pair<string, string>> stale; // (document, name) known stale
};

Names read_names(const fs::path& p) {
    Names n;
    std::istringstream in(read(p));
    for (string l; std::getline(in, l);) {
        if (l.empty() || l.starts_with("#")) continue;
        std::vector<string> f;
        std::size_t s = 0;
        for (std::size_t k; (k = l.find('\t', s)) != string::npos; s = k + 1) f.push_back(l.substr(s, k - s));
        f.push_back(l.substr(s));
        if (f[0] == "stale" && f.size() == 3) n.stale.emplace(f[1], f[2]);
        else if (f.size() == 2 || f.size() == 3) n.reasons[f[0]] = {f[1], f.size() == 3 ? f[2] : ""};
    }
    return n;
}

int layout(const fs::path& root, const Tree& t) {
    const string text = read(root / "CLAUDE.md");
    const auto a = text.find("## Directory layout\n");
    const auto b = a == string::npos ? string::npos : text.find("\n## ", a + 1);
    if (b == string::npos) {
        std::fprintf(stderr, "CLAUDE.md: no '## Directory layout' section\n");
        return 1;
    }
    const string section = text.substr(a, b - a);
    std::set<string> dirs;
    for (const auto& f : t.files)
        if (f.starts_with("include/spatium/") && f.ends_with(".hpp")) {
            const string parent = fs::path(f).parent_path().generic_string();
            const string d = parent.size() > 16 ? parent.substr(16) : "";
            if (!d.empty() && !d.starts_with("vendor")) dirs.insert(d);
        }
    int missing = 0;
    for (const auto& d : dirs)
        if (section.find("include/spatium/" + d + "/") == string::npos) {
            std::fprintf(stderr, "CLAUDE.md's Directory layout does not mention include/spatium/%s/\n", d.c_str());
            ++missing;
        }
    std::printf("CLAUDE.md's Directory layout: %zu directories, %d missing\n", dirs.size(), missing);
    return missing ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: docs_check ROOT [--update-baseline | --layout]\n");
        return 2;
    }
    const fs::path root = argv[1];
    const Tree t = walk(root);
    if (t.documents.empty() || !fs::exists(root / "CLAUDE.md")) {
        std::fprintf(stderr, "docs_check: %s is not the root of the tree\n", root.string().c_str());
        return 2;
    }
    if (argc > 2 && !std::strcmp(argv[2], "--layout")) return layout(root, t);
    const fs::path names_path = root / "docs/doc-names.tsv";
    const Names names = read_names(names_path);
    std::vector<Finding> left;
    std::set<std::pair<string, string>> still;
    for (const auto& f : check(root, t)) {
        const string base = fs::path(f.token).filename().string();
        const string core = std::regex_replace(f.token, std::regex(R"(<.*|\(\)$)"), "");
        const string last = core.substr(core.rfind("::") == string::npos ? 0 : core.rfind("::") + 2);
        bool reasoned = false;
        for (const string& key : {f.token, base, last})
            if (const auto it = names.reasons.find(key); it != names.reasons.end() && it->second.applies(f.doc)) reasoned = true;
        if (reasoned) continue;
        if (names.stale.contains({f.doc, f.token})) {
            still.emplace(f.doc, f.token);
            continue;
        }
        left.push_back(f);
    }
    std::vector<std::pair<string, string>> gone;
    std::ranges::set_difference(names.stale, still, std::back_inserter(gone));
    if (argc > 2 && !std::strcmp(argv[2], "--update-baseline")) {
        std::istringstream in(read(names_path));
        string kept;
        for (string l; std::getline(in, l);)
            if (!l.starts_with("stale\t")) kept += l + "\n";
        std::set<std::pair<string, string>> stale = still;
        for (const auto& f : left) stale.emplace(f.doc, f.token);
        for (const auto& [d, n] : stale) kept += "stale\t" + d + "\t" + n + "\n";
        std::ofstream(names_path, std::ios::binary) << kept;
        std::printf("docs/doc-names.tsv: %zu stale names kept, %zu added, %zu resolved\n", still.size(), left.size(), gone.size());
        return 0;
    }
    for (const auto& f : left) std::fprintf(stderr, "%s:%d: `%s`: %s\n", f.doc.c_str(), f.line, f.token.c_str(), f.why.c_str());
    for (const auto& [d, n] : gone) std::printf("resolved since the baseline: %s `%s` (run --update-baseline to keep the gain)\n", d.c_str(), n.c_str());
    std::printf("%zu documents: %zu names not in the tree, %zu known stale\n", t.documents.size(), left.size(), still.size());
    if (!left.empty())
        std::fprintf(stderr, "A name renamed or removed: correct the document. One that means to name nothing in the tree -- a deletion\n"
                             "recorded, a proposal, a build output, another project's, a notation -- goes in docs/doc-names.tsv with its reason.\n");
    return left.empty() ? 0 : 1;
}
