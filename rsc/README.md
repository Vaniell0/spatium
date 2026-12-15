# RSC: Route Synthesis & Certification

RSC is the glue of the library: within what Spatium defines, it can find a route that is missing, choose
among the routes that exist, turn a second route into a test, and lower a route into a cheaper form, and it
learns from every search it runs. Its line goes back to AlphaDev and AlphaTensor on one side and Wolfram on
the other: a search over a library's own operations, answering with the steps it took and how far they can be
trusted. Put to a project, it is a set of tools that keeps the project in order and helps it grow: it finds
where the project is wrong or says the same thing twice, fills the gaps between implementations, and takes no
change without a check.

The first consumer it is built toward is the black-hole scene: light bent by a real metric, through analytic
pieces RSC synthesised and certified, fast enough to draw because what was learned is baked into the scene.

## Why it can be trusted

The library is a graph. Its nodes are types, spaces and representations; its edges are operations,
derivations and adapters (`Real50`, `Dual`, lowering to GLSL). Many pairs of paths between the same two nodes
must agree, and every such pair is a test nobody had to write. Two of the library's deepest bugs were found
that way, by paths that disagreed. So the library is its own oracle: a search is for a second path to an
answer already defined, never for the answer.

Every job has three roles:

- **reference**: what the library already defines, a function or a relation;
- **search**: a way to another route to the same result;
- **certificate**: where, and how strongly, the route agrees with the reference.

A job without a reference or a certificate is not an RSC job. Because nothing is taken without a check,
whoever proposes may be wrong, and a model may propose before it is any good.

Research here is production: what a search finds enters the library only as a generated, reviewable,
regenerable artifact held by tests, under the same rules as code a person writes. The only asymmetry is the
direction of dependency: `rsc/` depends on the library, the library never on `rsc/`.

Who owns what. RSC holds the solutions and the tools: search, synthesis, certification, lowering, the loop and
its judge. The library holds the mathematics they run on, models included: a softmax over a linear score, a
tanh net and a score tree (`include/spatium/algebra/models/`), the step rules AdaGrad, Adam and Muon
(`include/spatium/algebra/analysis/`), fitting, entropy, cross-entropy and KL (`include/spatium/statistics/`),
each held by two paths like any other domain of the library. RSC works because the library can train models
by its own means.

## What drives it

The loop below is a dynamical system, and what it lowers is a free energy, F = E - tS. E is the energy of the
description: the bits of the project's description per capability it holds, a capability counted on the closure
of its laws, so a law that becomes a consequence of others is not lost. S is the entropy of what the project can
do: the variety of efficient routes, implementations and specialisations it holds, each with what it saves in cost.
The temperature t sets which wins. Hot, a specialisation is taken that pays in description for speed, a template
for one space that halves a running time though E does not fall; cold, ten such specialisations become one concept
described once, every route kept. The regulation is E against S, and the schedule of t is what to work on next.

A proposer, a model or a search, works at t > 0: it makes variants. The judge and the library's laws are the exact
side, the limit t -> 0. A law does not say where to grow; growth goes where proposals fall outside the known laws and
the judge accepts them, and a law that holds on some spaces and breaks on their neighbours marks the edge of a domain.
Compressing is finding the symmetry under which variants are one.

The judge measures it. L is the law code's -O0 IR in bits, each instruction coded by its opcode under the project's own
frequencies (the cross-entropy of a model of order zero, which a model of the code later replaces); K is the facts the
spaces hold over every spelling of their terms, an equality of numbers two facts (a <= b and b <= a), so a space's count
depends on its own values alone; S is the entropy of the routes. For a change it accepts it reports dE, dS and the
temperature t* = dE / dS at which the move starts to lower F: above it where dS > 0, below it where dS < 0, at every t
or none where S does not move. A move is ordered with no t chosen; t is the schedule's. The first move measured, the
exact hyperbolic distance, left S where it was and raised E by 0.0005 bits a fact: it was taken on its task, not on F.
The laws and the routes see different defects: a distance 1e-8 off at zero passes the routes (within their tolerance)
and fails the laws, and a distance scaled by 1.001 passes every law up to size 7, since the one that ties it to the
metric, d^2 = g(log, log), needs size 8.

## One loop, four quarters

Each quarter is a verb, not a method. Synthesis can enumerate, search a tree, fit, or follow a model;
certification can sample, bound over a box, or set two paths against each other; lowering can straighten,
rewrite the IR or specialise; learning can fit a table, a tree, a net or a loop. Which method answers a job is
chosen by measurement on that job, the cheapest one the check accepts, and not fixed in advance. The tree
search is both the teacher of what is learned and its second check.

| quarter | what it does | built | where |
|---|---|---|---|
| synthesise | finds a route that is missing, or cheaper than the reference | routes over the typed graph, run and certified; particular analytic solutions on an interval, in pieces where one expression does not reach the tolerance; the laws of the spaces, found by enumeration | `rsc/core/graph.hpp`, `rsc/spatium/find.hpp`, `rsc/spatium/rsc_laws.cpp`, `rsc/spatium/categorical_laws.hpp` (the laws of the distributions sized at run time in double, float and Interval); the synthesis of particular solutions in `include/spatium/answer/synthesis.hpp`, in the library because the site's page calls it |
| certify | says where and how strongly a route agrees with the reference | pairs of paths with the bound each path promises; certificates on a dense sample; numbers whose proved digits are counted by `Interval`; a judge that takes a change only on checks | `tests/symmetry/`, `include/spatium/core/interval.hpp`, `rsc/spatium/rsc_judge.cpp`, `rsc/core/judge.hpp` |
| lower | the same route in a cheaper form, checked by a pair against the form before | IR fields lowered to POD and GLSL, the interpreter against the lowered form | `include/spatium/io/field_glsl.hpp` |
| learn | keeps a memory of searches that makes the next one cheaper | the tree search makes the targets (the distribution of its visits, the result of a game); a student is fitted to them and distilled down to the cheapest rung that still agrees with the search, its cost counted in bits; the derivations of the laws written out as training items | `rsc/core/tree_search.hpp`, `rsc/spatium/rsc_laws.cpp`; the models it fits are the library's |

A search ends in one of four outcomes, the verbs of RSC; lowering is both a quarter of the loop and the outcome
that puts a route into a cheaper form:

| verb | meaning |
|---|---|
| find | build a route that is missing, or cheaper than the reference |
| witness | an independent second route becomes a test, even when it is not cheaper |
| choose | among routes that exist, by features of the query, learned and then distilled into a tree |
| lower | the same route in a cheaper form (straightened, IR, GLSL, specialised to a scene), checked by a pair |

The currency is cost, counted in calls rather than time, against tolerance, given by the certificate. A
search that finds nothing within its budget leaves a record too: the gap it hit is a measured border. Every
decision a verb makes leaves a row to learn from: what was there, what was chosen, what the check said.

## The game

Two players and a judge.

- The **breaker** looks for an input, or a sequence of calls, on which a law or a contract fails: degenerate,
  extreme, coincident, aligned, not finite. Every case it finds is shrunk to the smallest one and becomes a
  regression test, so the tests grow from real violations.
- The **fixer** changes the code until the case holds and nothing else got worse.
- The **judge** decides by running checks, and cannot be talked round.

A player is scored against the other player, never on an absolute scale.

## Who runs the loop

An agent owns it: it reads the state of the project, picks the next move (break here, fix there, a test for
this clause, an abstraction in that cluster), calls the tools and the judge, and records the game. The tools
are its hands and the judge its conscience; its goal is the gain the judge measured, and its memory is the
map, the laws, past verdicts and the loopholes found. Today the agent is a general model run headless; the
first fix it made alone, the hyperbolic distance of a point from itself, was taken by the judge.

On a project, the part of the loop that runs today is the loop of tasks over the laws:

1. **Survey.** `rsc_laws discover` enumerates the laws and leaves them as data; it is dear and is run when
   a branch is grown.
2. **Regression.** `rsc_laws hold` evaluates that data again on every change, a column per object, on the columns
   `rsc_laws changed` says a change reached.
3. **Task.** A finder writes a task: an object that breaks what its neighbours keep, a contract no test
   reaches, a meaning written twice.
4. **Proposal.** `rsc_propose.py --task N` hands it to the fixer in a work tree of its own, with nothing it can
   push.
5. **Verdict.** `rsc_judge BRANCH --task N` decides; a branch it accepts becomes a pull request.

The judge checks, in order: the size of the change, every test of the base kept by name, the build, the
tests, the task done, no law lost where the change reached. Then it measures where the change moves F (`--energy REV`
gives one state's); that orders the branches it took and never refuses one. Each way a branch slipped through becomes a rule
and a case the rule must refuse. A finder earns its place by the past: replayed on the trees before the
project's fixes, it must catch some of them.

## The place of a model

This is settled and mostly not built: today the tree search and the models it trains exist, the store of
weights and the baking do not.

A model is the memory of searches. Its weights hold what the searches over the library found, are fetched
when a project is built rather than retrained, and are cached; they accumulate, they are not a disposable
cache. One body of weights serves many policies, each a way of doing one verb on one kind of task. It is an
expectation, what should hold before it is checked: it says where to look and what to propose, and it is never
the judge. It takes a slot only by beating the rule that holds it, on the ladder threshold, decision tree,
boundary, nearest anchors, small net, search with a value estimate; the simplest rung that passes a held-out
measure is what ships. The teacher is the certificate, and tree search turns an exact, dear referee into
targets a cheap model can learn: the full distribution of the search's visits, not one chosen move.

Cross-entropy and KL are the one measure across the loop. Cross-entropy in bits is the length of a route's
description under a model; KL is how far a student is from its teacher. Synthesis keeps the shorter of two
expressions that agree, distillation the cheaper rung at the same KL, growth the component that shortens the
library with everything written through it: the same rule each time.

What is learned is baked: a model assembles the choice or the chain, and the scene or the program then runs
without the model in the loop.

## How it is used

- **In Spatium, without a model.** The verbs run on the library's own means: synthesis by its mathematics, the tree
  search, and certified pieces where one expression does not hold, so a scene can be lowered and a route found with no
  network in the loop.
- **From the library.** A choice point takes a chooser (`Chooser` in `include/spatium/core/concepts.hpp`); what
  RSC learns there ships as a generated header under the library's tests, as the prototype's policy for
  continuous collision once did.
- **As a question.** A formula or a question goes in; the answer comes back with its steps, its certificate
  and pieces where no one expression holds (the answer door in `include/spatium/answer/`, the site's calculator).
- **On a project.** The loop of tasks above, on Spatium and on GoodNet, a plugin network kernel.
- **As a route query.** How to get B from A over the typed graph: `rsc_route`.

## Attaching RSC to a project

A project gets an adapter: a program of its own, beside the project and outside Spatium, that includes `rsc/core`
from a copy of a pinned commit of Spatium (`git archive` of the commit into a directory of its own, never the live
checkout, which builds against whatever branch is checked out) and gives the engine what only the project knows. Two adapters hold this method today, one for SQLite and one for a filesystem's tools; what they taught is
below. The rule for every layer: each of its functions is connected, and each gets its checks (the laws it takes
part in) and its opponents (what must agree with it, and what moves its inputs to where it breaks). Two
implementations of one judgement are opponents with no model to write: a checker's two modes run over the project's
own test images found, on the first pass, one mode reporting hundreds of errors where the other reported none.

**What the adapter declares.**

- A signature: the operations and their sorts. Numbers of different meaning get sorts of their own (an offset is
  not a count, a length not an angle; in Spatium a number's degree in length is part of its type), or the engine
  orders them against each other and records chance.
- The spaces, which are what must agree: a reference model, the levels of a CPU dispatch, node sizes, builds of
  the project with different options, the scalars of a matrix. A law one space breaks and its neighbours keep is a
  task; a law that holds on some spaces and breaks on the rest marks a domain.
- The tuples, shaped to reach code: around each size the code branches on, at the edges of every width it reads,
  degenerate and coincident inputs. Coverage says which shape is missing; repeated tuples are waste.
- Stateful objects by value: a term is a recipe (a start and steps) replayed on a scratch object reset after each
  evaluation. Memory and speed are measured before the enumeration is sized.
- A project in another language needs no second engine. The engine asks a space to evaluate a batch of terms on
  fixed tuples; a library with a C interface is loaded and called in process, anything else answers a batch over a
  pipe (one process for a thousand terms, not one a term).

**Controls written before the run.** Turn the reference (break the model on purpose): every change must land on the
model alone. Revert a known fix: changes must land on every implementation and none on the model. Replay the
finder over the history before the project's fixes, with a control for false alarms; a finder earns its place by
catching some. When the bug a fix closes is older than the commits replayed, each old tree carries that fix on top,
or the old bug fires on every tree and the control cannot hold; one tree left without it must give the changes the
current code gives without the fix, which also shows the replay reaches the old code. A control that does not come out as written is a defect of the adapter, found before any of the
project.

**What is measured.** The free energy, as the judge measures it here (`rsc/core/judge.hpp`):

- L, the description: the project's -O0 IR with debug information, by clang, read by `rsc/core/ir_length.hpp` with
  a prefix that picks the project's own source files, each function once, in bits under the opcode frequencies.
- K, what it holds: law_engine `held` on a world enumerated with every spelling kept, over one universe of terms for
  every state compared, so a function a state lacks is an undefined term there and holds nothing. Two states are
  compared on one build: a gcc and a clang build of Spatium differ by 35 facts in 338 000, rounding at the tolerance.
- S, what it does efficiently: the targets of a fixed workload (each statement or kind of call one target), each a
  count of instructions retired in user space -- a count, not a time, so measurements may run side by side -- the
  least of two runs, the spread kept as the target's noise.
- A move between two states carries dE, dS and t*; a change of a target below its noise counts as none.

**How it enters the project's pipeline.** The record (`laws.json` or its like) is data under version control and is
checked by a test a space, so a regression fails the project's own test run; the report and the tasks are
regenerated from the record and held to it. A change is asked again only on the spaces it reaches: by the include
closure the compiler reports, or by the call graph of the -O0 IR (which laws a changed function reaches). The judge
takes a change on its checks and orders what it takes by the energy.

**Coverage and triage.** Coverage per checker against the project's own tests, with the lines only the laws reach,
is the yardstick and the refuter: in the filesystem's tree it found a function no test calls and a branch no test
takes (the step back to the previous leaf, which a walk by fresh searches cannot take at all: the node level already
lands in the left leaf). When
the tuples grow, laws that now fail equally on every space were chance; order laws across families of a sort are
weaker than equalities. What was looked at and found no defect is kept with its reason.

**Traps met.** An enumeration that merges equal terms builds only on the terms it kept, so a defect that keeps two
terms apart breeds terms that count on every space: K is counted over every spelling. Counting facts by pairs is
super-additive in the operations: one of SQLite's 18 tabled functions built only under an option took 45 % of the
C layer's facts with it, every composition through it gone. gcc reads `-emit-llvm` as an entry point and writes
assembly, so L needs clang. A release that predates exporting its internal functions holds nothing on that layer,
which is not the same as being able to do nothing. A project's own test that matches an error message can be
vacuous: one grepped for a capitalised message for years after the message was lowercased, and passed whatever the
checker said -- a project's tests get the same must-fail as the laws (break the code, see the test fail). Test
leftovers (mounts, loop devices, device-mapper devices, which pin loop devices) are cleared after each test; NixOS
has no `/bin/bash`.

**What two projects showed.** SQLite over 62 releases (3.4.0 to 3.54.0 and the 3.8.x series): S over 18 targets of
one workload rose from 0 to 34 bits, most of it in a hot stretch from 3.7.0 to 3.12 (a GROUP BY by index 22 times
cheaper at 3.7.0, a LIKE with ORDER BY 50 times cheaper at 3.8.5); later moves pay more description a bit of
speed. L fell between no two releases but one, so at the grain of releases the project grows
by accretion and a cold phase shows only where K outgrows L; 16 of 61 releases lower F at no temperature by these
measures, which says what the laws and the workload do not yet cover. The filesystem's tree layer: 273 laws at
size 7 on four spaces, the reference turned landing on the model alone, a known fix reverted landing on every node
size and not the model.

**An inbox: what the latest runs added.** Kept here as found, to be folded into the sections above when the
filesystem's tools line closes; each line is a measurement with its tree behind it.

- The breaker as a search, not a fixed list of moves: a tuple takes a sequence of moves, searched by
  `rsc/core/tree_search.hpp`. On Spatium's 25 spaces at one budget (540 tuples each): fixed moves broke 17 laws on
  6 spaces, random chains 125 on 14, the search 90 on 8, and only the search found the finest one (a distance of
  3e-4 from a point to itself, after a chain of moves). The 45 shrunk breaks became matrix inputs (`rsc/spatium/breaks.inc`),
  53 laws that held only at the sampler's scale left the record (637 to 966 recorded, since laws once derived from
  them are now written directly), and 5 real defects became tasks (4 to 9 in `tasks.json`). A search with no model
  is narrower than random chains and deeper where it looks: there is something to learn.
- Coverage of the laws against the project's own tests, on one source file (SQLite's amalgamation, 51 794 lines):
  its 1 099 test files run 95.9 % of them, the laws 23.8 %, the laws with seeded inputs 25.6 %, the laws with the
  project's test inputs 80.6 %. The laws alone reach 173 lines (the JSONB validity check, unistr, the time functions); no
  one runs 1 945. Breadth is the project's tests', what is found in lines no test runs is the laws'.
- The hunt as a sanitizer in a CI job, then offered upstream: a run over a corpus in both modes, where a report is
  a failure whatever the exit code, a timeout is a hang and a disagreement of the modes a failure. The harness of
  the project tried tolerates every exit code but two, so a sanitizer that recovers passes its job.
- Build options are a space, the same kind of measurement as a block size or a check mode: a finding that lives
  only under one provider of an optional library is a measurement of that axis.
- The first laws outside the spaces (2026-12-15): one signature over the complex numbers, the quaternions, the
  octonions and the dual numbers (`rsc/spatium/hyper_laws.hpp`), 1 762 laws, of which the commutativity of the product
  holds everywhere but the quaternions and the octonions, its associativity everywhere but the octonions, and
  `i*i = 0` on the dual numbers alone, so a domain is read off the record.
- The vectors (`rsc/spatium/vector_laws.hpp`, 2026-12-15): one signature on `Vec` in double and float for N of 2, 3 and 4,
  1 345 laws; a space is a rounding as well as a type, so the record says which laws a float keeps.
- What Spatium asks of its own engine, set 2026-12-14: nothing in Python drives the compiler or checks the tree;
  the laws reach every line of the library's host code, and the device code through the programs lowered from the
  IR, each checked against the hand-written shader it replaces until that file is deleted.

## What is measured, good and bad

- Over numbers a chain space collapses: 9 765 625 paths at depth 10 reach 13 836 states, and a learned
  heuristic there needs 1.6 to 1.7 times the nodes of breadth-first search and solves 90.8 % against 100 %.
  The ratio of paths to distinct states picks how to search.
- A chain found on one space, replayed on others, meets a relative specification three times in three and an
  absolute one once in three: structure transfers, constants do not.
- Laws found on samples are mostly chance until a number's degree in length is part of its type and the
  breaker moves the inputs: 970 classes of spaces without them, 25 with.
- A fix that removes a defect shortens the description: the hyperbolic distance made exact took the laws from
  834 to 637. That fix was proposed by a general model run headless and taken by the judge.
- Learning from the search's answer beats learning from reward alone: cross-entropy 0.955 against REINFORCE
  0.551 at 2000 updates on the same dispatcher.
- On chess a linear policy is cheaper than any tree that imitates it: 416 bits against 13 403 at nearly equal
  agreement, so a tree is for distilling what is not linear.
- An attempt by the fixer is bounded by building, not by thinking: two builds from cold are about 25 of its 50
  minutes.
- The law check would not have caught the library's past fixes: 0 of the 13 it could build, and its tolerance
  of 1e-6 cannot see a fix at 1e-10. One finder covers a narrow slice.
- The shape of the call map says little about where bugs were: AUC 0.65-0.72 here and 0.57-0.58 on GoodNet
  against size, as the literature finds; history (churn, files changed together) is the stronger signal.
- Why bugs happened, in 113 past fixes of Spatium and GoodNet: a contract no code checked at a boundary, and one
  meaning written twice (one shutdown fault fixed three times, in three sibling plugins).
- A low-rank model of the law table is better calibrated than the rules and no better at anything else: the
  table holds about 2 kbit, too shallow for a model.
- On GoodNet, with sanitizers: 1523 tests, a leak at shutdown (a task posted before shutdown that never runs
  keeps its state), and the project's own sanitizer build no longer compiling with its compiler; the shared
  teardown suite runs on 4 of its 9 link plugins.

## Where things are

`rsc/core` is generic: a typed graph with the query for routes, and the tree search; it includes nothing of the
library. `rsc/spatium` binds it to this library: the graph (`gen_graph`), the routes and their witness pairs
(`rsc_find`), the laws, the judge and the fixer, each described in the root `CLAUDE.md`. The answer door the
site calls, with the synthesis it runs, lives in the library, `include/spatium/answer/`: the boundary is who waits,
not whether there is a search. What runs while a person waits, bounded and reproducible, is the library's; open-ended
search, learning and the loop over a project are `rsc/`, and what they find reaches the door as artifacts. How a project
is attached is the section above. The design not built yet, the contract of a job, how bringing RSC into another
project was first designed, and the prototype of 2026-09 are in
[`docs/roadmap/rsc/README.md`](../docs/roadmap/rsc/README.md); where the idea came from, in
[`docs/open-problem-rsc.md`](../docs/open-problem-rsc.md).
