# Validation record

Validated source: the files delivered in this project archive.

## Execution performed

| Check | Recorded result |
| --- | --- |
| Default GCC build (`make`) | Passed, no compiler warnings |
| Automated suite (`./test_runner`) | Passed, including 108 signed-bound differential cases |
| Deterministic extended fuzzer (`./fuzzer 4000`) | Completed: 2,668 valid programs, 1,332 malformed programs, no crash |
| AddressSanitizer and UndefinedBehaviorSanitizer (`make sanitize`) | Passed automated suite and 500-iteration fuzz sample |

Tests cover safe and rejected transformations, loop-vs-preheader execution, self loops, multiple backedges, irreducible regions, nested hoists, dynamic storage, invalid syntax and out-of-range constants, and conditional nonhoistable division.

## Scope and remaining validation

- Runtime comparisons use a bounded interpreter: a successful finite test is evidence of equivalence for those inputs, not a proof for all paths/programs.
- The installed environment did not contain Flex/Bison and its package mirror was unavailable, so the default, functionally equivalent handwritten frontend was compiled and exercised. `lexer.l` and `parser.y` have been updated, but their regenerated C output was **not** compiled or tested here. To validate on a machine with the tools installed: `make generate && make clean && make USE_FLEX=1 && make test`.
- No separate model of real C pointer aliasing, memory operations, `volatile`, exceptional behavior, or undefined signed arithmetic is implemented. Optimizations operate on the limited TAC instruction set and its explicitly documented arithmetic model.
