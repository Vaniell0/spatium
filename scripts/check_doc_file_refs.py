#!/usr/bin/env python3
"""Check that every source file named in the docs actually exists.

This exists because of the class of staleness found by hand 2026-09-15:
`docs/concept-driven-physics.md` §4.2 listed `test_block_b_finish.cpp`,
`test_block_c_close.cpp` and `test_block_d_start.cpp` as the tests
covering three sections of the physics work. None of the three had
existed for three weeks -- they were the "Block A/B/C/D" milestone names
that an earlier pass reports having stripped, surviving as *file names*,
which read as a checkable reference and were not.

The point worth generalising from that find: the document's *ideas* were
all still correct. What rotted was exclusively the parts a reader could
check -- a file name, a test count, a line count. Those are facts about
the tree, and a document that types them by hand is promising to retype
them every time the tree moves. This script keeps that promise for the
file names, mechanically, instead of relying on the next person (or
agent) to notice by hand.

What it checks: every token in the documentation that looks like one of
our source files (a known extension, optionally with a directory prefix)
names a file that exists somewhere in the tree. Matching is by basename,
so a doc may write `build.hpp` or `include/spatium/io/build.hpp` and
both resolve.

What it does NOT check, deliberately:

  * that the description beside the name is accurate. Narrower and
    cheaper than that, on purpose -- same call as
    check_claude_md_layout.py.
  * the reverse direction. A doc claiming a file was *removed* when it
    still exists is the other half of this failure class (ROADMAP's
    audit entry said exactly that about cloth_sphere_probe.cpp, found in
    the same pass), and it is not mechanically checkable: "removed" is
    prose, not a reference. It stays a human job.
  * counts. A test or LOC count is derivable too, but the honest fix
    there is to stop writing the number down, which is what §4.2 now
    does, rather than to check it on every commit.

A name may be legitimately absent for four reasons, and each one has to
be written down in NOT_IN_TREE below with which reason it is: the doc
records a deletion and has to name the deleted thing; the doc proposes a
file that is not written yet; the file is generated at build time; or it
belongs to another project. Writing the reason next to the name is the
point -- "this file does not exist" is then a stated fact rather than an
accident, which is the whole difference this script is trying to make.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Documentation that gets checked. Everything a reader is pointed at.
DOC_GLOBS = ["docs/*.md", "docs/roadmap/*.md", "docs/roadmap/*/*.md", "README.md", "CONTRIBUTING.md", "CLAUDE.md", "rsc/README.md"]

# Extensions that name something in this tree rather than a concept.
# `.dot` is deliberately absent: `n.dot(u)` in a code sample is a vector
# operation, and the one real .dot file (docs/dependency-graph.dot) is
# already covered by gen_dependency_graph.py --check.
EXTENSIONS = {".cpp", ".hpp", ".cu", ".cuh", ".cppm", ".py", ".md"}

# Directories that hold build output or vendored third-party code, whose
# contents must not satisfy a reference from our own docs.
SKIP_DIRS = {".git", ".direnv", "result", "vendor"}

# Names the docs may use without a file behind them, each with its reason.
NOT_IN_TREE = {
    # -- the doc records a deletion, so it has to name the deleted thing
    "dimensions.md": "folded into tests/test_dimension_theorems.cpp 2026-10-06 (it only repeated that test's header); ROADMAP's history entries name it",
    "capabilities.md": "split into docs/capabilities/<domain>.md 2026-10-07 (one shared generated table conflicted at every merge); the roadmap entry naming it records the split",
    "CHANGELOG.md": "deleted by the 2026-08-26 audit; the entry naming it records the deletion",
    "blackhole_gr_demo.cpp": "deleted 2026-09-26, replaced by blackhole_live.cpp; ROADMAP's history entries name it",
    "parameter_free.hpp": "deleted 2026-12-11 with LayerDoG, MuonDoG and PolyAverage; the roadmap entry naming it records the deletion",
    "gen_graph.py": "replaced 2026-12-11 by gen_graph.cpp, which the build compiles; the roadmap entries naming it record what it did",
    "rsc_find.py": "replaced 2026-12-11 by rsc_find.cpp and find.hpp, compiled by the build; the roadmap entries naming it record what it did",
    "emit.py": "replaced 2026-12-11 by find.hpp, which writes the routes; the roadmap entries naming it record what it did",
    "test_rsc_find.py": "replaced 2026-12-11 by tests/test_rsc_find.cpp; the roadmap entries naming it record what it did",
    "blackhole_demo.cpp": "deleted 2026-09-26, replaced by blackhole_live.cpp; ROADMAP's history entries name it",
    "test_block_b_finish.cpp": "never existed; ROADMAP's correction entry names it to say so",
    "test_block_c_close.cpp": "never existed; ROADMAP's correction entry names it to say so",
    "test_block_d_start.cpp": "never existed; ROADMAP's correction entry names it to say so",
    "table.cpp": "never existed; ROADMAP's corrected table-renderer entry names the old wrong path",
    # -- removed with the CUDA kernels in gpu/ 2026-10-30 (the Vulkan path renders the same
    # -- holes from the metric's IR, docs/gpu.md); ROADMAP's history entries name them
    "derive_christoffel.py": "removed 2026-10-30 with gpu/; ROADMAP's history entries name it",
    "geodesic_kernel.cu": "removed 2026-10-30 with gpu/; ROADMAP's history entries name it",
    "verify_cuda_render.cpp": "removed 2026-10-30 with gpu/; ROADMAP's history entries name it",
    "kerr_render_kernel.cu": "removed 2026-10-30 with gpu/; ROADMAP's history entries name it",
    "render_4k_frame.cpp": "removed 2026-10-30 with gpu/; ROADMAP's history entries name it",
    "schwarzschild_render_kernel.cu": "removed 2026-10-30 with gpu/; ROADMAP's history entries name it",
    # -- removed with the RSC prototype 2026-10-20 (tag rsc-prototype-final); the docs that
    # -- record its numbers still name its files
    "test_ipc_toolkit.cpp": "removed 2026-10-21 with the ipc-toolkit dependency, tag ipc-toolkit-final",
    "build_info.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "base_task.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "custom_layer.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "describe.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "toy_search.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "embedded_base.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "task.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "tier1_ops.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "train.hpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "dispatch_cost.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "embed_checkpoint.py": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "supervised_vs_reinforce.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_base.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_dispatcher.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_geodesic.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_integrator.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_mesh.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_precision.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "test_rsc_train.cpp": "removed 2026-10-20 with the RSC prototype, tag rsc-prototype-final; rsc/README.md describes it",
    "embedded_base_data.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "ccd_chooser_tree.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "ccd_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "ccd_policy.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "ccd_queries.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "ccd_synthesize.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "chain.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "checkpoint.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "comparison_task.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "dispatcher.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "distill_tree.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "explicit_contact_window.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "geodesic_task.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "integrator_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "linear_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "mesh_collisions.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "mesh_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "mesh_task.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "metric_calibrate.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "ode_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "precision_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "precision_task.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "registry.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "rootfind_ops.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "rootfind_task.hpp": "removed 2026-10-20, tag rsc-prototype-final",
    "search_heuristic.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "solver_cost.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "tessellation_error.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "test_rsc_ccd.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "test_rsc_chain.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "test_rsc_linear.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "train_base.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    "transfer.cpp": "removed 2026-10-20, tag rsc-prototype-final",
    # -- proposed, not written yet
    "build_json.hpp": "proposed in ROADMAP as the first consumer of function names; not written",
    # -- generated at build time, so it only ever exists inside a build dir
        # -- another project's tree
    "micro_wkv.py": "lives in the noesis repository, not this one",
    "muon.py": "the reference Muon optimizer, github.com/KellerJordan/Muon; read whole for algebra/analysis/optimize.hpp",
}


def real_files() -> dict[str, list[Path]]:
    """Every file in the tree, indexed by basename."""
    index: dict[str, list[Path]] = {}
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(ROOT)
        if rel.parts[0].startswith("build") or rel.parts[0] in SKIP_DIRS:
            continue
        index.setdefault(path.name, []).append(rel)
    return index


# A path-ish token: optional directory parts, then a name with a known
# extension. Anchored so `foo.cpp` inside `my_foo.cpp` doesn't match, and
# so a glob is skipped whole rather than matched from after its `*` --
# `examples/cloth_*_demo.cpp` is a pattern, and there is nothing to
# resolve it against.
TOKEN = re.compile(
    r"(?<![\w./*?-])((?:[\w.-]+/)*[\w.-]+(?:" + "|".join(re.escape(e) for e in EXTENSIONS) + r"))(?![\w])"
)


def referenced(doc: Path) -> set[tuple[str, int]]:
    """Every file-looking token in a document, with its line number."""
    out: set[tuple[str, int]] = set()
    for lineno, line in enumerate(doc.read_text(encoding="utf-8").splitlines(), 1):
        for match in TOKEN.finditer(line):
            token = match.group(1)
            # A URL path is someone else's tree, not ours.
            if "://" in line[: match.start()].rsplit(" ", 1)[-1]:
                continue
            out.add((token, lineno))
    return out


def main() -> int:
    index = real_files()
    problems: list[str] = []

    docs = sorted({p for g in DOC_GLOBS for p in ROOT.glob(g)})
    checked = 0

    for doc in docs:
        for token, lineno in sorted(referenced(doc)):
            name = token.rsplit("/", 1)[-1]
            checked += 1
            if name in NOT_IN_TREE:
                continue
            if name not in index:
                problems.append(
                    f"{doc.relative_to(ROOT)}:{lineno}: names `{token}`, which does not exist"
                )

    if problems:
        print("Documentation names files that are not in the tree:\n", file=sys.stderr)
        for p in problems:
            print(f"  {p}", file=sys.stderr)
        print(
            "\nEither the file was renamed and the doc still says the old name, or the\n"
            "doc describes something that was never written. If the doc means to name a\n"
            "file that has no counterpart in the tree -- one it records as deleted, one\n"
            "it only proposes, one generated at build time, or one belonging to another\n"
            "project -- add it to NOT_IN_TREE in scripts/check_doc_file_refs.py with\n"
            "which of those it is.",
            file=sys.stderr,
        )
        return 1

    print(f"All {checked} file references across {len(docs)} documents resolve.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
