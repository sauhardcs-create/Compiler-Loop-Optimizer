#include "tac.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

TACInstruction *tac_code = NULL;
size_t tac_count = 0, tac_capacity = 0;

static void *checked_realloc(void *p, size_t n, size_t sz) {
    if (sz && n > SIZE_MAX / sz) { fputs("allocation overflow\n", stderr); abort(); }
    void *r = realloc(p, n * sz);
    if (!r && n) { fputs("out of memory\n", stderr); abort(); }
    return r;
}
#define GROW(buf, cap, need) do { \
    if ((need) > (cap)) { \
        size_t newcap = (cap) ? (cap) : 8; \
        while (newcap < (need)) { if (newcap > SIZE_MAX / 2) abort(); newcap *= 2; } \
        (buf) = checked_realloc((buf), newcap, sizeof(*(buf))); (cap) = newcap; \
    } \
} while (0)

char *tac_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *r = checked_realloc(NULL, n, 1);
    memcpy(r, s, n);
    return r;
}
void tac_replace(char **dest, const char *src) {
    char *s = tac_strdup(src);
    free(*dest);
    *dest = s;
}
int tac_is_number(const char *s, int64_t *v) {
    if (!s || !*s) return 0;
    char *end; errno = 0;
    intmax_t result = strtoimax(s, &end, 10);
    if (errno == ERANGE || *end || result < INT64_MIN || result > INT64_MAX) return 0;
    if (v) *v = (int64_t)result;
    return 1;
}
static int eq(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
int tac_writes(const TACInstruction *t, const char *name) {
    return t && t->op <= OP_SHL && eq(t->res, name);
}
int tac_reads(const TACInstruction *t, const char *name) {
    if (!t || !name) return 0;
    if (t->op == OP_ASSIGN) return eq(t->arg1, name);
    if (t->op >= OP_ADD && t->op <= OP_SHL) return eq(t->arg1, name) || eq(t->arg2, name);
    if (t->op == OP_IF_GOTO) return eq(t->arg1, name) || eq(t->arg2, name);
    return 0;
}
TACInstruction tac_make(OpType op, const char *res, const char *a, const char *b, const char *label) {
    TACInstruction t = {0}; t.op = op;
    t.res = tac_strdup(res); t.arg1 = tac_strdup(a); t.arg2 = tac_strdup(b); t.label = tac_strdup(label);
    return t;
}
void tac_release(TACInstruction *t) {
    if (!t) return;
    free(t->res); free(t->arg1); free(t->arg2); free(t->label);
    memset(t, 0, sizeof(*t));
}
static void refresh_ids(void) { for (size_t i = 0; i < tac_count; i++) tac_code[i].id = i; }
void tac_insert(size_t idx, TACInstruction t) {
    if (idx > tac_count) abort();
    GROW(tac_code, tac_capacity, tac_count + 1);
    memmove(tac_code + idx + 1, tac_code + idx, (tac_count - idx) * sizeof(*tac_code));
    tac_code[idx] = t; tac_count++; refresh_ids();
}
void tac_append(TACInstruction t) { tac_insert(tac_count, t); }
void tac_remove(size_t idx) {
    if (idx >= tac_count) abort();
    tac_release(&tac_code[idx]);
    memmove(tac_code + idx, tac_code + idx + 1, (tac_count - idx - 1) * sizeof(*tac_code));
    tac_count--; refresh_ids();
}
void tac_truncate(size_t n) {
    if (n > tac_count) abort();
    while (tac_count > n) tac_release(&tac_code[--tac_count]);
    refresh_ids();
}
void add_tac_label(const char *s) { tac_append(tac_make(OP_LABEL, NULL, NULL, NULL, s)); }
void add_tac_assign(const char *r, const char *s) { tac_append(tac_make(OP_ASSIGN, r, s, NULL, NULL)); }
void add_tac_binary(const char *r, const char *a, OpType op, const char *b) { tac_append(tac_make(op, r, a, b, NULL)); }
void add_tac_goto(const char *s) { tac_append(tac_make(OP_GOTO, NULL, NULL, NULL, s)); }
void add_tac_if_goto(const char *a, OpType rel, const char *b, const char *s) {
    TACInstruction t = tac_make(OP_IF_GOTO, NULL, a, b, s); t.relop = rel; tac_append(t);
}
static int symbol_in_use(const char *s, int labels) {
    for (size_t i = 0; i < tac_count; i++) {
        TACInstruction *t = &tac_code[i];
        if (labels ? (t->op == OP_LABEL && eq(t->label, s)) :
            (eq(t->res,s) || eq(t->arg1,s) || eq(t->arg2,s))) return 1;
    }
    return 0;
}
static char *unique_symbol(const char *prefix, int labels) {
    for (size_t k = 0;; k++) {
        char buf[160]; snprintf(buf, sizeof(buf), "%s%zu", prefix, k);
        if (!symbol_in_use(buf, labels)) return tac_strdup(buf);
        if (k == SIZE_MAX) abort();
    }
}
char *tac_unique_label(const char *p) { return unique_symbol(p, 1); }
char *tac_unique_var(const char *p) { return unique_symbol(p, 0); }

void free_cfg(CFG *cfg) {
    if (!cfg) return;
    for (size_t i = 0; i < cfg->block_count; i++) {
        BasicBlock *b = cfg->blocks[i];
        free(b->name); free(b->instrs); free(b->preds); free(b->succs); free(b);
    }
    free(cfg->blocks); memset(cfg, 0, sizeof(*cfg));
}
void reset_tac_and_cfg(CFG *cfg) {
    free_cfg(cfg);
    tac_truncate(0); free(tac_code); tac_code = NULL; tac_capacity = 0;
}
void identify_leaders(void) {
    if (!tac_count) return;
    for (size_t i = 0; i < tac_count; i++) { tac_code[i].is_leader = 0; tac_code[i].id = i; }
    tac_code[0].is_leader = 1;
    for (size_t i = 0; i < tac_count; i++) {
        TACInstruction *t = &tac_code[i];
        if (t->op == OP_LABEL) t->is_leader = 1;
        if (t->op == OP_GOTO || t->op == OP_IF_GOTO) {
            if (i + 1 < tac_count) tac_code[i + 1].is_leader = 1;
            for (size_t j = 0; j < tac_count; j++)
                if (tac_code[j].op == OP_LABEL && eq(t->label, tac_code[j].label))
                    tac_code[j].is_leader = 1;
        }
    }
}
void build_basic_blocks(CFG *cfg) {
    free_cfg(cfg);
    BasicBlock *cur = NULL;
    for (size_t i = 0; i < tac_count; i++) {
        if (!cur || tac_code[i].is_leader) {
            cur = calloc(1, sizeof(*cur)); if (!cur) abort();
            cur->id = cfg->block_count;
            char buf[48]; snprintf(buf, sizeof(buf), "B%zu", cur->id);
            cur->name = tac_strdup(buf);
            GROW(cfg->blocks, cfg->block_capacity, cfg->block_count + 1);
            cfg->blocks[cfg->block_count++] = cur;
        }
        GROW(cur->instrs, cur->instr_capacity, cur->instr_count + 1);
        cur->instrs[cur->instr_count++] = &tac_code[i];
    }
    if (cfg->block_count) cfg->entry = cfg->blocks[0];
}
static BasicBlock *label_block(CFG *cfg, const char *label) {
    for (size_t i = 0; i < cfg->block_count; i++) {
        BasicBlock *b = cfg->blocks[i];
        if (b->instr_count && b->instrs[0]->op == OP_LABEL && eq(b->instrs[0]->label, label)) return b;
    }
    return NULL;
}
static void add_edge(BasicBlock *a, BasicBlock *b) {
    if (!b) return;
    for (size_t i = 0; i < a->succ_count; i++) if (a->succs[i] == b) return;
    GROW(a->succs, a->succ_capacity, a->succ_count + 1);
    GROW(b->preds, b->pred_capacity, b->pred_count + 1);
    a->succs[a->succ_count++] = b; b->preds[b->pred_count++] = a;
}
void build_cfg_edges(CFG *cfg) {
    for (size_t i = 0; i < cfg->block_count; i++) {
        BasicBlock *b = cfg->blocks[i]; b->pred_count = b->succ_count = 0;
    }
    for (size_t i = 0; i < cfg->block_count; i++) {
        BasicBlock *b = cfg->blocks[i];
        TACInstruction *t = b->instrs[b->instr_count - 1];
        if (t->op == OP_GOTO || t->op == OP_IF_GOTO) add_edge(b, label_block(cfg, t->label));
        if (t->op != OP_GOTO && i + 1 < cfg->block_count) add_edge(b, cfg->blocks[i + 1]);
    }
}
void rebuild_cfg(CFG *cfg) { identify_leaders(); build_basic_blocks(cfg); build_cfg_edges(cfg); }
void print_op(OpType op) {
    const char *ops[] = {"=", "+", "-", "*", "/", "<<", "<", "<=", ">", ">=", "==", "!="};
    if (op <= OP_NE) printf("%s", ops[op]);
}
void print_tac(const TACInstruction *t) {
    if (t->op == OP_LABEL) printf("%s:", t->label);
    else if (t->op == OP_GOTO) printf("goto %s", t->label);
    else if (t->op == OP_IF_GOTO) { printf("if %s ", t->arg1); print_op(t->relop); printf(" %s goto %s", t->arg2,t->label); }
    else if (t->op == OP_ASSIGN) printf("%s = %s",t->res,t->arg1);
    else { printf("%s = %s ", t->res,t->arg1); print_op(t->op); printf(" %s",t->arg2); }
}
void print_tac_program(void) {
    puts("\nTHREE-ADDRESS CODE:");
    for (size_t i=0;i<tac_count;i++) { printf(" %4zu: ",i); print_tac(tac_code+i); puts(""); }
}
void print_basic_blocks(const CFG *cfg) {
    for (size_t i=0;i<cfg->block_count;i++) {
        BasicBlock *b=cfg->blocks[i]; printf("\n%s\n",b->name);
        for (size_t j=0;j<b->instr_count;j++) { printf("  "); print_tac(b->instrs[j]); puts(""); }
        printf("  preds:"); for(size_t j=0;j<b->pred_count;j++) printf(" %s",b->preds[j]->name);
        printf(" | succs:"); for(size_t j=0;j<b->succ_count;j++) printf(" %s",b->succs[j]->name); puts("");
    }
}
static void reachability(const CFG *cfg, unsigned char *r) {
    if (!cfg->block_count) return;
    size_t *stack = checked_realloc(NULL, cfg->block_count, sizeof(*stack));
    size_t len=0; r[0]=1; stack[len++]=0;
    while (len) {
        BasicBlock *b=cfg->blocks[stack[--len]];
        for(size_t i=0;i<b->succ_count;i++) { size_t id=b->succs[i]->id;
            if (!r[id]) { r[id]=1; stack[len++]=id; }
        }
    }
    free(stack);
}
Dominators compute_dominators(const CFG *cfg) {
    size_t n=cfg->block_count;
    Dominators d={0}; d.count=n;
    if (!n) return d;
    if (n>SIZE_MAX/n) abort();
    d.data=calloc(n*n,1); if(!d.data) abort();
    unsigned char *reachable=calloc(n,1), *next=calloc(n,1);
    if(!reachable || !next) abort();
    reachability(cfg,reachable);
    for(size_t i=0;i<n;i++) for(size_t j=0;j<n;j++)
        d.data[i*n+j] = reachable[i] ? (i==0 ? (j==0) : reachable[j]) : (i==j);
    int changed;
    do {
        changed=0;
        for(size_t i=1;i<n;i++) {
            if(!reachable[i]) continue;
            BasicBlock *b=cfg->blocks[i];
            for(size_t j=0;j<n;j++) next[j]=reachable[j];
            size_t count=0;
            for(size_t p=0;p<b->pred_count;p++) {
                size_t pred=b->preds[p]->id;
                if(!reachable[pred]) continue;
                count++;
                for(size_t j=0;j<n;j++) next[j] &= d.data[pred*n+j];
            }
            if (!count) memset(next,0,n);
            next[i]=1;
            if(memcmp(next,d.data+i*n,n)) { memcpy(d.data+i*n,next,n); changed=1; }
        }
    } while(changed);
    free(reachable); free(next); return d;
}
int dominates(const Dominators *d, size_t node, size_t by) {
    return d && node<d->count && by<d->count && d->data[node*d->count+by];
}
void free_dominators(Dominators *d) { free(d->data); memset(d,0,sizeof(*d)); }
void print_dominators(const CFG *cfg, const Dominators *d) {
    for(size_t i=0;i<cfg->block_count;i++) {
        printf("Dom(%s):",cfg->blocks[i]->name);
        for(size_t j=0;j<cfg->block_count;j++) if(dominates(d,i,j)) printf(" %s",cfg->blocks[j]->name);
        puts("");
    }
}
int loop_contains(const NaturalLoop *l, size_t id) {
    for(size_t i=0;i<l->block_count;i++) if(l->blocks[i]==id) return 1;
    return 0;
}
static void loop_add(NaturalLoop *l, size_t id) {
    if(loop_contains(l,id)) return;
    GROW(l->blocks,l->block_capacity,l->block_count+1); l->blocks[l->block_count++]=id;
}
LoopSet detect_loops(const CFG *cfg, const Dominators *dom) {
    LoopSet loops={0}; size_t n=cfg->block_count;
    if(!n) return loops;
    unsigned char *reachable=calloc(n,1); if(!reachable) abort(); reachability(cfg,reachable);
    size_t *stack=checked_realloc(NULL,n,sizeof(*stack));
    for(size_t i=0;i<n;i++) {
        if(!reachable[i]) continue;
        BasicBlock *tail=cfg->blocks[i];
        for(size_t e=0;e<tail->succ_count;e++) {
            size_t h=tail->succs[e]->id;
            if(!reachable[h] || !dominates(dom,i,h)) continue;
            size_t lidx=loops.count;
            for(size_t j=0;j<loops.count;j++) if(loops.items[j].header==h) { lidx=j; break; }
            if(lidx==loops.count) {
                GROW(loops.items,loops.capacity,loops.count+1);
                memset(loops.items+loops.count,0,sizeof(*loops.items));
                loops.items[loops.count].header=h;
                loops.items[loops.count].latch=i;
                loops.items[loops.count].preheader=SIZE_MAX;
                loops.count++;
            }
            NaturalLoop *loop=&loops.items[lidx];
            loop_add(loop,h); loop_add(loop,i);
            unsigned char *seen=calloc(n,1); if(!seen) abort();
            size_t top=0; seen[h]=seen[i]=1;
            if(i!=h) stack[top++]=i;
            while(top) {
                BasicBlock *b=cfg->blocks[stack[--top]];
                for(size_t p=0;p<b->pred_count;p++) {
                    size_t id=b->preds[p]->id;
                    if(!reachable[id] || seen[id] || !dominates(dom,id,h)) continue;
                    seen[id]=1; loop_add(loop,id);
                    if(id!=h) stack[top++]=id;
                }
            }
            free(seen);
        }
    }
    free(stack); free(reachable);
    for(size_t li=0;li<loops.count;li++) {
        NaturalLoop *l=&loops.items[li];
        BasicBlock *h=cfg->blocks[l->header];
        size_t candidate=SIZE_MAX;
        for(size_t p=0;p<h->pred_count;p++) {
            BasicBlock *pred=h->preds[p];
            if(loop_contains(l,pred->id)) continue;
            TACInstruction *last=pred->instrs[pred->instr_count-1];
            if(candidate!=SIZE_MAX || pred->succ_count!=1 || last->op!=OP_GOTO ||
               !eq(last->label,h->instrs[0]->label)) {candidate=SIZE_MAX;break;}
            candidate=pred->id;
        }
        l->preheader=candidate;
    }
    return loops;
}
void free_loops(LoopSet *loops) {
    for(size_t i=0;i<loops->count;i++) free(loops->items[i].blocks);
    free(loops->items); memset(loops,0,sizeof(*loops));
}
void print_loops(const CFG *cfg, const LoopSet *loops) {
    printf("Natural loops detected: %zu\n",loops->count);
    for(size_t i=0;i<loops->count;i++) {
        const NaturalLoop *l=loops->items+i;
        printf("Loop %zu (header %s, representative latch %s):",i+1,cfg->blocks[l->header]->name,cfg->blocks[l->latch]->name);
        for(size_t j=0;j<l->block_count;j++) printf(" %s",cfg->blocks[l->blocks[j]]->name);
        puts("");
    }
}
/* Inserts a branch-only preheader when the immediately preceding physical block
 * is outside the loop or has no fall-through. Returns 1 only if TAC changed.
 * Explicit outside jumps are retargeted; back edges remain on the old header.
 */
int ensure_loop_preheader(CFG *cfg, const NaturalLoop *loop) {
    if(!loop || loop->header>=cfg->block_count) return 0;
    BasicBlock *h=cfg->blocks[loop->header];
    if(!h->instr_count || h->instrs[0]->op!=OP_LABEL) return 0;
    const char *name=h->instrs[0]->label;
    size_t idx=h->instrs[0]->id;
    int outside=0, already=0;
    for(size_t p=0;p<h->pred_count;p++) {
        BasicBlock *pred=h->preds[p];
        if(loop_contains(loop,pred->id)) continue;
        outside++;
        if(pred->instr_count && pred->instrs[pred->instr_count-1]->op==OP_GOTO &&
           eq(pred->instrs[pred->instr_count-1]->label,name) &&
           pred->succ_count==1) already=1;
    }
    if(outside==1 && already) return 0;
    if(loop->header>0) {
        BasicBlock *prev=cfg->blocks[loop->header-1];
        TACInstruction *t=prev->instrs[prev->instr_count-1];
        if(loop_contains(loop,prev->id) && t->op!=OP_GOTO) return 0;
    }
    /* Explicit redirects only from outside CFG predecessors. */
    size_t n=0;
    size_t *rewrite=checked_realloc(NULL,(outside ? (size_t)outside : 1),sizeof(*rewrite));
    for(size_t p=0;p<h->pred_count;p++) {
        BasicBlock *pred=h->preds[p];
        if(loop_contains(loop,pred->id)) continue;
        TACInstruction *t=pred->instrs[pred->instr_count-1];
        if((t->op==OP_GOTO || t->op==OP_IF_GOTO) && eq(t->label,name)) rewrite[n++]=t->id;
    }
    char *label=tac_unique_label("__preheader_");
    char *original=tac_strdup(name);
    for(size_t j=0;j<n;j++) tac_replace(&tac_code[rewrite[j]].label,label);
    /* The inserted GOTO prevents preheader fall-through from running body twice. */
    tac_insert(idx,tac_make(OP_LABEL,NULL,NULL,NULL,label));
    tac_insert(idx+1,tac_make(OP_GOTO,NULL,NULL,NULL,original));
    free(rewrite); free(label); free(original);
    return 1;
}
