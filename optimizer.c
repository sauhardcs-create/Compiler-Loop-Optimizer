#include "tac.h"
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Checked arithmetic uses the GCC/Clang 128-bit extension to avoid UB. */
__extension__ typedef __int128 i128;

static int eq(const char *a, const char *b) {return a && b && !strcmp(a,b);}
static int pure(const TACInstruction *t) {
    if(t->op==OP_DIV) {
        int64_t divisor,dividend;
        /* A known nonzero divisor is safe except INT64_MIN / -1. When
         * divisor == -1, require a literal non-overflowing dividend. */
        return tac_is_number(t->arg2,&divisor) && divisor!=0 &&
               (divisor!=-1 || (tac_is_number(t->arg1,&dividend) && dividend!=INT64_MIN));
    }
    return t->op==OP_ASSIGN || t->op==OP_ADD || t->op==OP_SUB ||
           t->op==OP_MUL || t->op==OP_SHL;
}
static size_t block_for(const CFG *cfg, size_t index) {
    for(size_t i=0;i<cfg->block_count;i++) {
        BasicBlock *b=cfg->blocks[i];
        if(index>=b->instrs[0]->id && index<=b->instrs[b->instr_count-1]->id) return i;
    }
    return SIZE_MAX;
}
static size_t loop_defs(const CFG *cfg, const NaturalLoop *l, const char *v, size_t *sole) {
    size_t count=0;
    if(!v || tac_is_number(v,NULL)) return 0;
    for(size_t b=0;b<l->block_count;b++) {
        BasicBlock *bb=cfg->blocks[l->blocks[b]];
        for(size_t j=0;j<bb->instr_count;j++)
            if(tac_writes(bb->instrs[j],v)) {count++;if(sole)*sole=bb->instrs[j]->id;}
    }
    return count;
}
static int instr_dominates(const CFG *cfg, const Dominators *dom, size_t def, size_t use) {
    size_t a=block_for(cfg,def),b=block_for(cfg,use);
    return a!=SIZE_MAX && b!=SIZE_MAX && (a==b ? def<use : dominates(dom,b,a));
}
static int stable_operand(const CFG *cfg, const Dominators *dom, const NaturalLoop *l,
                          const char *operand, size_t use, const unsigned char *invariant) {
    if(!operand) return 1;
    if(tac_is_number(operand,NULL)) return 1;
    size_t def=SIZE_MAX;
    size_t count=loop_defs(cfg,l,operand,&def);
    if(!count) return 1;
    return count==1 && invariant[def] && instr_dominates(cfg,dom,def,use);
}
static int safe_destination(const CFG *cfg, const Dominators *dom,
                            const NaturalLoop *l, size_t index) {
    const TACInstruction *t=&tac_code[index];
    if(!t->res || tac_is_number(t->res,NULL) || loop_defs(cfg,l,t->res,NULL)!=1) return 0;
    if(tac_reads(t,t->res)) return 0;
    size_t own=block_for(cfg,index);
    /* Destination must be defined before every read inside the loop. */
    for(size_t b=0;b<l->block_count;b++) {
        BasicBlock *bb=cfg->blocks[l->blocks[b]];
        for(size_t j=0;j<bb->instr_count;j++) {
            TACInstruction *u=bb->instrs[j];
            if(u->id!=index && tac_reads(u,t->res) && !instr_dominates(cfg,dom,index,u->id)) return 0;
        }
    }
    /* Hoisting an otherwise-dead write is safe only for nontrapping operations;
     * we impose the stronger rule that the definition executes on all exits
     * and all back edges. It prevents conditional/speculative LICM. */
    for(size_t b=0;b<l->block_count;b++) {
        BasicBlock *bb=cfg->blocks[l->blocks[b]];
        for(size_t e=0;e<bb->succ_count;e++) {
            size_t target=bb->succs[e]->id;
            if(target==l->header || !loop_contains(l,target)) {
                if(!dominates(dom,bb->id,own)) return 0;
            }
        }
    }
    return 1;
}
static size_t find_preheader(const CFG *cfg, const NaturalLoop *loop) {
    BasicBlock *header=cfg->blocks[loop->header];
    BasicBlock *pre=NULL;
    for(size_t i=0;i<header->pred_count;i++) {
        BasicBlock *p=header->preds[i];
        if(loop_contains(loop,p->id)) continue;
        if(pre) return SIZE_MAX;
        pre=p;
    }
    if(!pre || pre->succ_count!=1) return SIZE_MAX;
    TACInstruction *last=pre->instrs[pre->instr_count-1];
    if(last->op!=OP_GOTO || !eq(last->label,header->instrs[0]->label)) return SIZE_MAX;
    return last->id; /* insertion index before transfer */
}
static int discover_invariants(const CFG *cfg, const Dominators *dom,
                              const NaturalLoop *l, unsigned char *found) {
    int changed, total=0;
    do {
        changed=0;
        for(size_t b=0;b<l->block_count;b++) {
            BasicBlock *bb=cfg->blocks[l->blocks[b]];
            for(size_t j=0;j<bb->instr_count;j++) {
                TACInstruction *t=bb->instrs[j]; size_t at=t->id;
                if(found[at] || !pure(t) || !t->res || !t->arg1 ||
                   ((t->op!=OP_ASSIGN) && !t->arg2)) continue;
                if(!safe_destination(cfg,dom,l,at)) continue;
                if(!stable_operand(cfg,dom,l,t->arg1,at,found)) continue;
                if(t->op!=OP_ASSIGN && !stable_operand(cfg,dom,l,t->arg2,at,found)) continue;
                /* Shift count must be a known valid constant; dynamic shifts may trap. */
                if(t->op==OP_SHL) {
                    int64_t shift=0;
                    if(!tac_is_number(t->arg2,&shift) || shift<0 || shift>62) continue;
                }
                found[at]=1;changed=1;total++;
            }
        }
    } while(changed);
    return total;
}
static int normalize_preheaders(CFG *cfg) {
    Dominators dom=compute_dominators(cfg);
    LoopSet loops=detect_loops(cfg,&dom);
    int changed=0;
    /* Inner first is useful for nested loops. */
    for(size_t size=1;size<=cfg->block_count && !changed;size++) {
        for(size_t i=0;i<loops.count && !changed;i++) if(loops.items[i].block_count==size)
            changed=ensure_loop_preheader(cfg,loops.items+i);
    }
    free_loops(&loops);free_dominators(&dom);
    if(changed) rebuild_cfg(cfg);
    return changed;
}
void optimize_licm(CFG *cfg) {
    if(!cfg) return;
    rebuild_cfg(cfg);
    size_t moved=0;
    for(;;) {
        if(normalize_preheaders(cfg)) continue;
        Dominators dom=compute_dominators(cfg);
        LoopSet loops=detect_loops(cfg,&dom);
        int edit=0;
        for(size_t size=1;size<=cfg->block_count && !edit;size++) {
            for(size_t i=0;i<loops.count && !edit;i++) {
                NaturalLoop *l=loops.items+i;
                if(l->block_count!=size) continue;
                size_t pre=find_preheader(cfg,l);
                if(pre==SIZE_MAX) continue;
                unsigned char *invariant=calloc(tac_count ? tac_count : 1,1);
                if(!invariant) abort();
                discover_invariants(cfg,&dom,l,invariant);
                /* Hoist in def-before-use order. If needed, the next iteration
                 * discovers dependent invariants after their parent moved. */
                for(size_t at=0;at<tac_count && !edit;at++) if(invariant[at]) {
                    TACInstruction *t=tac_code+at;
                    if(!stable_operand(cfg,&dom,l,t->arg1,at,invariant)) continue;
                    if(t->op!=OP_ASSIGN && !stable_operand(cfg,&dom,l,t->arg2,at,invariant)) continue;
                    /* Never move an operand before its defining instruction. */
                    if(t->arg1 && !tac_is_number(t->arg1,NULL) &&
                       loop_defs(cfg,l,t->arg1,NULL)) continue;
                    if(t->op!=OP_ASSIGN && t->arg2 && !tac_is_number(t->arg2,NULL) &&
                       loop_defs(cfg,l,t->arg2,NULL)) continue;
                    TACInstruction copy=tac_make(t->op,t->res,t->arg1,t->arg2,t->label);
                    copy.relop=t->relop;
                    tac_insert(pre,copy);
                    tac_remove(at+(pre<=at));
                    moved++;edit=1;
                }
                free(invariant);
            }
        }
        free_loops(&loops);free_dominators(&dom);
        if(!edit) break;
        rebuild_cfg(cfg);
    }
    printf("LICM: hoisted %zu instructions.\n",moved);
}

static int is_update(const TACInstruction *t, const char *iv, int64_t *step) {
    int64_t s=0;
    if((t->op!=OP_ADD && t->op!=OP_SUB) || !eq(t->res,iv) ||
       !eq(t->arg1,iv) || !tac_is_number(t->arg2,&s)) return 0;
    if(t->op==OP_SUB) {if(s==INT64_MIN) return 0;s=-s;}
    if(!s) return 0;
    *step=s;return 1;
}
static int valid_factor(const TACInstruction *t, int64_t *factor) {
    int64_t f;
    if(t->op==OP_MUL) {
        if(!tac_is_number(t->arg2,&f) || f==0) return 0;
    } else if(t->op==OP_SHL) {
        if(!tac_is_number(t->arg2,&f) || f<0 || f>61) return 0;
        f=(int64_t)1<<f;
    } else return 0;
    *factor=f;return 1;
}
static int fits(i128 x) {return x>=INT64_MIN && x<=INT64_MAX;}
static char *number(int64_t n) {char buf[64];snprintf(buf,sizeof(buf),"%" PRId64,n);return tac_strdup(buf);}
static int only_one_latch(const CFG *cfg, const Dominators *dom, const NaturalLoop *l) {
    size_t backedges=0;
    for(size_t b=0;b<l->block_count;b++) {
        BasicBlock *bb=cfg->blocks[l->blocks[b]];
        for(size_t e=0;e<bb->succ_count;e++)
            if(bb->succs[e]->id==l->header && dominates(dom,bb->id,l->header)) backedges++;
    }
    return backedges==1;
}
/* Strict, constant-bounded, no-wrap LFTR proof. Replacing an order comparison
 * by its scaled counterpart is forbidden unless both IV and scale are proven
 * to stay in range (not merely at the initial/terminal test points). */
typedef struct {int enabled;size_t init, update, branch;int64_t initval, limit, step, factor;} LFTR;
static LFTR prove_lftr(const CFG *cfg, const Dominators *dom, const NaturalLoop *l,
                       size_t mul, size_t update, const char *iv, int64_t step, int64_t factor) {
    LFTR proof={0};
    if(factor<=0 || !only_one_latch(cfg,dom,l)) return proof;
    BasicBlock *latch=cfg->blocks[l->latch];
    TACInstruction *branch=latch->instrs[latch->instr_count-1];
    if(branch->op!=OP_IF_GOTO || !eq(branch->label,cfg->blocks[l->header]->instrs[0]->label) ||
       !eq(branch->arg1,iv) || !tac_is_number(branch->arg2,&proof.limit)) return proof;
    if(!((step>0 && (branch->relop==OP_LT || branch->relop==OP_LE)) ||
         (step<0 && (branch->relop==OP_GT || branch->relop==OP_GE)))) return proof;
    if(!instr_dominates(cfg,dom,update,branch->id)) return proof;
    /* Single reachable exit must be the latch's fall-through edge. */
    size_t exits=0;
    for(size_t b=0;b<l->block_count;b++) {
        BasicBlock *bb=cfg->blocks[l->blocks[b]];
        for(size_t e=0;e<bb->succ_count;e++) if(!loop_contains(l,bb->succs[e]->id)) {
            exits++;
            if(bb!=latch) return proof;
        }
    }
    if(exits!=1) return proof;
    proof.init=SIZE_MAX;
    for(size_t j=0;j<tac_count;j++) {
        TACInstruction *t=tac_code+j;
        if(tac_writes(t,iv)) {
            if(j==update) continue;
            if(proof.init!=SIZE_MAX || t->op!=OP_ASSIGN || !tac_is_number(t->arg1,&proof.initval) ||
                loop_contains(l,block_for(cfg,j))) return (LFTR){0};
            proof.init=j;
        }
        if(tac_reads(t,iv) && j!=mul && j!=update && j!=branch->id) return (LFTR){0};
    }
    if(proof.init==SIZE_MAX || !instr_dominates(cfg,dom,proof.init,mul)) return (LFTR){0};
    i128 a=proof.initval, b=proof.limit, s=step;
    i128 low=(a<b?a:b), high=(a>b?a:b);
    if(step>0) high+=s; else low+=s;
    if(!fits(low) || !fits(high) || !fits(low*factor) || !fits(high*factor) ||
       !fits(b*factor) || !fits(s*factor)) return (LFTR){0};
    proof.enabled=1;proof.update=update;proof.branch=branch->id;
    proof.step=step;proof.factor=factor;
    return proof;
}
static void eliminate_primary(const LFTR *p, const char *iv, const char *sr) {
    /* After SR insertion there is one new initialization in the preheader and
     * one new recurrence after the old IV update. Find instructions by shape
     * rather than stale integer indexes. */
    size_t init=SIZE_MAX,update=SIZE_MAX,branch=SIZE_MAX,initialize_sr=SIZE_MAX;
    for(size_t i=0;i<tac_count;i++) {
        TACInstruction *t=&tac_code[i]; int64_t step;
        if(tac_writes(t,iv) && t->op==OP_ASSIGN && tac_is_number(t->arg1,NULL)) init=i;
        if(is_update(t,iv,&step) && step==p->step) update=i;
        if(t->op==OP_IF_GOTO && eq(t->arg1,iv) && tac_is_number(t->arg2,NULL)) branch=i;
        if(tac_writes(t,sr) && t->op==OP_MUL && eq(t->arg1,iv)) initialize_sr=i;
    }
    if(init==SIZE_MAX || update==SIZE_MAX || branch==SIZE_MAX || initialize_sr==SIZE_MAX) return;
    int64_t scaled=(int64_t)((i128)p->initval*p->factor);
    int64_t target=(int64_t)((i128)p->limit*p->factor);
    char *initial=number(scaled), *limit=number(target);
    TACInstruction *start=tac_code+initialize_sr;
    start->op=OP_ASSIGN; tac_replace(&start->arg1,initial);free(start->arg2);start->arg2=NULL;
    tac_replace(&tac_code[branch].arg1,sr);
    tac_replace(&tac_code[branch].arg2,limit);
    size_t del[2]={init,update};
    if(del[0]<del[1]) {size_t tmp=del[0];del[0]=del[1];del[1]=tmp;}
    tac_remove(del[0]);tac_remove(del[1]);
    free(initial);free(limit);
    printf("LFTR + primary IVE: eliminated %s and scaled its loop test.\n",iv);
}
static int reduce_once(CFG *cfg) {
    Dominators dom=compute_dominators(cfg);
    LoopSet loops=detect_loops(cfg,&dom);
    int changed=0;
    for(size_t size=1;size<=cfg->block_count && !changed;size++) {
        for(size_t lidx=0;lidx<loops.count && !changed;lidx++) {
            NaturalLoop *l=loops.items+lidx;
            if(l->block_count!=size) continue;
            size_t pre=find_preheader(cfg,l);
            if(pre==SIZE_MAX || !only_one_latch(cfg,&dom,l)) continue;
            for(size_t b=0;b<l->block_count && !changed;b++) {
                BasicBlock *bb=cfg->blocks[l->blocks[b]];
                for(size_t j=0;j<bb->instr_count && !changed;j++) {
                    TACInstruction *mul=bb->instrs[j];size_t mulidx=mul->id;
                    int64_t factor;
                    if(!valid_factor(mul,&factor) || !mul->res || !mul->arg1 ||
                        tac_is_number(mul->arg1,NULL) || eq(mul->res,mul->arg1) ||
                        loop_defs(cfg,l,mul->res,NULL)!=1) continue;
                    const char *iv=mul->arg1;
                    size_t update=SIZE_MAX;int64_t step=0;
                    if(loop_defs(cfg,l,iv,NULL)!=1) continue;
                    for(size_t k=0;k<l->block_count;k++) {
                        BasicBlock *other=cfg->blocks[l->blocks[k]];
                        for(size_t q=0;q<other->instr_count;q++) {
                            TACInstruction *t=other->instrs[q];
                            if(tac_writes(t,iv)) {
                                if(!is_update(t,iv,&step)) {update=SIZE_MAX;goto next_candidate;}
                                update=t->id;
                            }
                        }
                    }
                    if(update==SIZE_MAX || !instr_dominates(cfg,&dom,mulidx,update)) continue;
                    /* Exactly one update before each latch. */
                    for(size_t k=0;k<l->block_count;k++) {
                        BasicBlock *other=cfg->blocks[l->blocks[k]];
                        for(size_t e=0;e<other->succ_count;e++) if(other->succs[e]->id==l->header &&
                            !dominates(&dom,other->id,block_for(cfg,update))) goto next_candidate;
                    }
                    if(!fits((i128)step*factor)) continue;
                    /* The multiplication must dominate all uses of its result.
                     * Noncanonical internal cycles are excluded: they could
                     * advance the recurrence without visiting the header. */
                    for(size_t k=0;k<l->block_count;k++) {
                        BasicBlock *other=cfg->blocks[l->blocks[k]];
                        for(size_t q=0;q<other->instr_count;q++) {
                            TACInstruction *t=other->instrs[q];
                            if(t->id!=mulidx && tac_reads(t,mul->res) &&
                                !instr_dominates(cfg,&dom,mulidx,t->id)) goto next_candidate;
                            for(size_t e=0;e<other->succ_count;e++) {
                                size_t target=other->succs[e]->id;
                                if(loop_contains(l,target) && dominates(&dom,other->id,target) && target!=l->header)
                                    goto next_candidate;
                            }
                        }
                    }
                    {
                        LFTR lftr=prove_lftr(cfg,&dom,l,mulidx,update,iv,step,factor);
                        char *variable=tac_strdup(iv);
                        char *sr=tac_unique_var("__sr_");
                        char *scale=number(factor);
                        char *delta=number((int64_t)((i128)step*factor));
                        /* Preheader initializes from the current IV value.
                         * This is semantics-preserving even if its value is
                         * initialized along a different incoming CFG path. */
                        tac_insert(pre,tac_make(OP_MUL,sr,variable,scale,NULL));
                        if(pre<=mulidx) mulidx++;
                        if(pre<=update) update++;
                        TACInstruction *old=tac_code+mulidx;
                        old->op=OP_ASSIGN;tac_replace(&old->arg1,sr);
                        free(old->arg2);old->arg2=NULL;
                        char *result_name=tac_strdup(old->res);
                        tac_insert(update+1,tac_make(OP_ADD,sr,sr,delta,NULL));
                        printf("Strength reduction: %s = %s * %" PRId64 ", step %" PRId64 ".\n",
                            result_name?result_name:"<temp>",variable,factor,step);
                        free(result_name);
                        if(lftr.enabled) eliminate_primary(&lftr,variable,sr);
                        free(variable);free(sr);free(scale);free(delta);
                        changed=1;
                    }
next_candidate: ;
                }
            }
        }
    }
    free_loops(&loops);free_dominators(&dom);
    if(changed) rebuild_cfg(cfg);
    return changed;
}
void apply_strength_reduction_and_ive(CFG *cfg) {
    if(!cfg) return;
    rebuild_cfg(cfg);
    while(normalize_preheaders(cfg)) {}
    size_t count=0;
    while(reduce_once(cfg)) {
        count++;
        while(normalize_preheaders(cfg)) {}
    }
    printf("Strength reduction: %zu rewrites.\n",count);
}
