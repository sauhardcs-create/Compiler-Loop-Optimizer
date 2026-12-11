# Dynamic TAC Loop Optimizer (C)

This project is a teaching compiler for three-address code. It builds a control-flow graph (CFG), calculates dominators and natural loops, inserts safe loop preheaders, then performs conservative loop-invariant code motion (LICM), strength reduction (SR), linear-function test replacement (LFTR), and primary induction-variable elimination (IVE).

## Build and run

**No Flex/Bison installation is required** for the default build. `parser_fallback.c` is a tokenizing parser with the same accepted grammar and diagnostic format as `lexer.l` / `parser.y`.

```sh
make
./loop_optimizer
./loop_optimizer example.tac           # load from file, optimize, and print output
make test                               # integration and differential tests
make fuzz                               # deterministic grammar-aware fuzzing
make sanitize                           # GCC/Clang ASan + UBSan build, tests, fuzzing
```

If Flex and Bison **are installed**, `make generate` regenerates `parser.tab.c`, `parser.tab.h`, and `lex.yy.c`. Compile the generated frontend instead of the fallback parser with:

```sh
make clean
make USE_FLEX=1
```

`make clean && make` returns to the portable frontend. GCC or Clang with `-std=gnu11` is supported. The checked arithmetic in the optimizer uses a GCC/Clang 128-bit extension. This is not a Microsoft Visual C++ compiler target.

## Source files

| File | Purpose |
| --- | --- |
| `tac.h`, `tac.c` | Dynamically growing owned TAC strings/instructions, basic blocks and CFG edges, dominance matrix, natural loops, preheader construction, and printers |
| `optimizer.c` | Iterative multi-block LICM, multi-block SR, constant-bounded LFTR and primary IV elimination |
| `lexer.l`, `parser.y` | Flex/Bison grammar with locations, signed literals, `<<`, useful errors, and `%destructor` cleanup |
| `parser_fallback.c` | Production default, builds without Flex/Bison; location-aware, transactional parser |
| `parser_generated.c` | `parse_string` adapter for regenerated Flex/Bison sources |
| `main.c` | Interactive menu and file-based batch mode |
| `test_runner.c` | Bounded TAC interpreter and unit/integration/differential tests |
| `fuzzer.c` | Deterministic valid/invalid TAC stability test |

## TAC grammar

```text
L0:
i = 0
limit = 12
loop:
t = i << 2
x = limit + 7
i = i + 1
if i < 12 goto loop
exit:
answer = t
```

Accepted statements: `label:`, `destination = source`, binary `+`, `-`, `*`, `/`, `<<`, `goto label`, and `if a <|<=|>|>=|==|!= b goto label`. Literals are signed 64-bit integers. Identifiers/labels can exceed 32 characters. Whitespace, including newlines, separates tokens; newlines are not required between statements when the grammar is unambiguous.

## Analysis design

- All TAC fields own their strings; vectors for instructions, blocks, instructions per block, predecessors, successors, loop sets, and loop members expand with `realloc`. An out-of-memory allocation aborts with a diagnostic instead of silently truncating IR.
- CFG nodes contain pointers into the current TAC vector. After any instruction insertion or removal, **rebuild** the CFG before using those pointers. All supplied optimization passes do this.
- Dominators are solved iteratively for reachable CFG blocks. Back edges are admitted only when the target header dominates the latch. A visited set and bounded worklist prevent unbounded reverse traversal. Backedges to the same header are merged into a loop's block set. Irreducible multi-entry regions are **not** misidentified as reducible natural loops.
- Preheaders are generated with a fresh label and `goto` before the loop header. External branch edges are redirected to the preheader; loop backedges continue targeting the header. A lexical fall-through from an existing loop block is never intercepted. Where splitting cannot be proven safe, the optimizer skips that loop.
- LICM iteratively discovers loop invariants, including dependencies on other invariant definitions. A write must be unique in the loop; operands must be constants, defined outside the loop, or dominated by an earlier invariant. The candidate must dominate loop exit and backedge sources and dominate its in-loop uses. Division may be hoisted only when its divisor is a known nonzero constant, excluding signed division overflow; a conditional division that does not dominate all exits is rejected. No pointer/aliasing operations are in this TAC language.
- SR supports both increasing and decreasing IVs and multiplication or `<<` with valid constant factors. A candidate must dominate the IV update; the unique update must dominate the sole backedge. The recurrence is initialized in the preheader, written after the primary-IV update, and used at the original multiplication site. Other internal cycles are excluded conservatively.
- LFTR is performed only for **constant-bound, proven non-overflowing**, monotonically moving loops with a unique backedge, with the exit comparison after the IV update. It replaces the branch threshold with the scaled constant. It removes the original primary IV initialization/update only after a whole-program read/use scan establishes that IV is not needed elsewhere.

## Semantics and limitations

The integration-test interpreter uses **modular 64-bit arithmetic** for add/subtract/multiply/shift and signed interpretation for comparisons. Division by zero and division overflow are invalid execution events. This is an educational TAC model, not an optimizer for arbitrary C expressions: C signed-overflow rules, `volatile`, memory aliasing, pointer reads/writes, function calls, exceptions, and undefined/implementation-defined shift behavior would require a richer IR, memory-SSA/effect analysis, and a precisely specified language semantics. Avoid assuming transforms that are valid under this model are valid for unrestricted source C.

- LICM's all-exit dominance proof is intentionally *stricter* than the requested alternative involving destination liveness; it may miss profitable but dead-outside hoists rather than speculate unsafely.
- SR/LFTR rejects multiple backedges, unknown or mutable bounds for LFTR, zero steps, ambiguous definitions, and internal nonheader cycles. Plain SR can still apply when LFTR fails, preserving the IV and its original test.
- CFG/dominator computation uses straightforward dense dominance storage (`O(B²)` memory). Very large inputs are no longer truncated by hard-coded maxima but analysis still consumes time and memory proportional to program size.
- The generated parser has not been compiled in environments lacking Flex/Bison; the portable frontend is used for verified builds.

## Test matrix

`make test` checks long identifiers, over 1,200 instructions, over 180 blocks, transactional parsing failures, a self-loop, multiple latches, irreducible flow, multi-block LICM and SR, two outside-entry edges, nested hoisting, ambiguous variable definitions, conditional and unreachable division, zero and negative steps, power-of-two shifts, post-loop IV liveness, LFTR, and 108 signed-bound differential programs. The interpreter compares pre/post state of original variables and bounded termination behavior. `make fuzz` exercises valid loop programs, large acyclic CFGs, and malformed syntax; a successful fuzz run is evidence of stability, not a formal proof of zero crashes or semantic equivalence.
