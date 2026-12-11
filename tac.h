#ifndef TAC_H
#define TAC_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    OP_ASSIGN, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_SHL,
    OP_LT, OP_LE, OP_GT, OP_GE, OP_EQ, OP_NE,
    OP_GOTO, OP_IF_GOTO, OP_LABEL
} OpType;

typedef struct {
    OpType op, relop;
    char *res, *arg1, *arg2, *label;
    size_t id;
    unsigned is_leader, is_invariant;
} TACInstruction;

typedef struct BasicBlock {
    size_t id;
    char *name;
    TACInstruction **instrs;
    size_t instr_count, instr_capacity;
    struct BasicBlock **preds, **succs;
    size_t pred_count, pred_capacity, succ_count, succ_capacity;
} BasicBlock;

typedef struct {
    BasicBlock **blocks;
    size_t block_count, block_capacity;
    BasicBlock *entry;
} CFG;

typedef struct {
    size_t header, latch, preheader;
    size_t *blocks;
    size_t block_count, block_capacity;
} NaturalLoop;

typedef struct {
    NaturalLoop *items;
    size_t count, capacity;
} LoopSet;

typedef struct {
    unsigned char *data; /* indexed by data[block * count + dominator] */
    size_t count;
} Dominators;

extern TACInstruction *tac_code;
extern size_t tac_count, tac_capacity;

char *tac_strdup(const char *s);
int tac_is_number(const char *s, int64_t *value);
int tac_writes(const TACInstruction *t, const char *name);
int tac_reads(const TACInstruction *t, const char *name);
TACInstruction tac_make(OpType op, const char *res, const char *a, const char *b, const char *label);
void tac_release(TACInstruction *t);
void tac_insert(size_t index, TACInstruction t);
void tac_remove(size_t index);
void tac_append(TACInstruction t);
void tac_truncate(size_t length);
void add_tac_label(const char *label);
void add_tac_assign(const char *res, const char *arg1);
void add_tac_binary(const char *res, const char *arg1, OpType op, const char *arg2);
void add_tac_goto(const char *target);
void add_tac_if_goto(const char *arg1, OpType relop, const char *arg2, const char *target);
void tac_replace(char **dst, const char *src);
char *tac_unique_label(const char *prefix);
char *tac_unique_var(const char *prefix);

void reset_tac_and_cfg(CFG *cfg);
void free_cfg(CFG *cfg);
void identify_leaders(void);
void build_basic_blocks(CFG *cfg);
void build_cfg_edges(CFG *cfg);
void rebuild_cfg(CFG *cfg);
void print_op(OpType op);
void print_tac(const TACInstruction *t);
void print_tac_program(void);
void print_basic_blocks(const CFG *cfg);
Dominators compute_dominators(const CFG *cfg);
int dominates(const Dominators *dom, size_t node, size_t by);
void free_dominators(Dominators *dom);
void print_dominators(const CFG *cfg, const Dominators *dom);
LoopSet detect_loops(const CFG *cfg, const Dominators *dom);
void free_loops(LoopSet *loops);
void print_loops(const CFG *cfg, const LoopSet *loops);
int loop_contains(const NaturalLoop *loop, size_t block_id);
int ensure_loop_preheader(CFG *cfg, const NaturalLoop *loop);

void optimize_licm(CFG *cfg);
void apply_strength_reduction_and_ive(CFG *cfg);
int parse_string(const char *input);
#endif
