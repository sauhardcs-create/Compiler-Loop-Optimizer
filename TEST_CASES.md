# Manual validation examples

Run `make` and then `./loop_optimizer` (or use `./loop_optimizer input.tac` for non-interactive optimization). For the complete automated matrix, run `make test`.

## 1. LICM across two basic blocks

```text
a = 7
i = 0
header:
goto body
body:
x = a + 9
i = i + 1
if i < 4 goto header
exit:
out = x
```

Expected: `x = a + 9` is moved into the entry preheader; the loop retains correct updates, tests and output.

## 2. Multi-block strength reduction, LFTR and IVE

```text
i = 0
H:
t = i * 4
goto Update
Update:
i = i + 1
if i < 5 goto H
exit:
z = t
```

Expected: `__sr_*` is initialized to zero in the preheader and advanced by four per iteration. `t = i * 4` becomes `t = __sr_*`; the loop test becomes `if __sr_* < 20 goto H` and the unused basic IV `i` is eliminated.

## 3. Negative-step and bit-shift SR

```text
i = 9
H:
t = i << 3
i = i - 2
if i > 0 goto H
exit:
z = t
```

Expected: a recurrence advances by `-16`, the signed order comparison is safely scaled, and `i` is removed if unused after the loop.

## 4. Division safety

```text
i = 0
H:
if i >= 0 goto Skip
y = 50 / 0
Skip:
i = i + 1
if i < 3 goto H
exit:
z = i
```

Expected: the unreachable division remains unreachable and is never hoisted. Conversely, an unconditional division with constant divisor 3 (not -1) can be hoisted when it dominates loop exits and satisfies the operand/definition checks.

## 5. Multiple latches and irreducible control flow

Multiple backward branches to one dominated header form one merged natural loop. A strongly connected region entered through independent headers is not incorrectly classified as a reducible natural loop. Run `make test` for those test programs.

## 6. Parser failures and large programs

An invalid token (`@`), incomplete arithmetic statement, missing target label, duplicate label, or integer outside the signed 64-bit range must report an error and leave no partially parsed TAC. The automated tests also generate 1,200 instructions, 180 basic blocks, and identifiers longer than 32 characters.
