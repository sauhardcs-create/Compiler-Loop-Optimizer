/* Integration tests run a bounded TAC interpreter before and after passes.
 * Values use unsigned modular 64-bit arithmetic for +,-,* and <<;
 * relational comparisons interpret the same bits as signed 64-bit values.
 * This gives deterministic semantics even for overflow edge cases. */
#include "tac.h"
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

typedef struct {char *name;uint64_t value;} Cell;
typedef struct {Cell *cells;size_t count,cap;} State;
typedef struct {State state;int terminated,valid;size_t steps;} Result;
static uint64_t get(State *s,const char *name) {
    int64_t number;
    if(tac_is_number(name,&number)) return (uint64_t)number;
    for(size_t i=0;i<s->count;i++) if(!strcmp(s->cells[i].name,name)) return s->cells[i].value;
    return 0;
}
static void put(State *s,const char *name,uint64_t value) {
    for(size_t i=0;i<s->count;i++) if(!strcmp(s->cells[i].name,name)) {s->cells[i].value=value;return;}
    if(s->count==s->cap) {s->cap=s->cap?2*s->cap:16;s->cells=realloc(s->cells,s->cap*sizeof(*s->cells));if(!s->cells)abort();}
    s->cells[s->count++]=(Cell){tac_strdup(name),value};
}
static void cleanup(State *s) {for(size_t i=0;i<s->count;i++) free(s->cells[i].name);free(s->cells);memset(s,0,sizeof(*s));}
static size_t target(const char *label) {
    for(size_t i=0;i<tac_count;i++) if(tac_code[i].op==OP_LABEL && !strcmp(tac_code[i].label,label)) return i;
    return SIZE_MAX;
}
static int cmp(uint64_t a,uint64_t b,OpType op) {
    int64_t x=(int64_t)a,y=(int64_t)b;
    switch(op) {case OP_LT:return x<y;case OP_LE:return x<=y;case OP_GT:return x>y;
    case OP_GE:return x>=y;case OP_EQ:return x==y;case OP_NE:return x!=y;default:return 0;}
}
static Result evaluate(size_t budget) {
    Result r={0};r.valid=1;
    for(size_t pc=0;pc<tac_count && r.steps<budget;r.steps++) {
        TACInstruction *t=tac_code+pc;
        uint64_t a,b,v=0;
        switch(t->op) {
        case OP_LABEL:pc++;break;
        case OP_GOTO:pc=target(t->label);if(pc==SIZE_MAX)r.valid=0;break;
        case OP_IF_GOTO:
            if(cmp(get(&r.state,t->arg1),get(&r.state,t->arg2),t->relop)) {
                pc=target(t->label);if(pc==SIZE_MAX)r.valid=0;
            }else pc++;
            break;
        case OP_ASSIGN:put(&r.state,t->res,get(&r.state,t->arg1));pc++;break;
        default:
            a=get(&r.state,t->arg1);b=get(&r.state,t->arg2);
            switch(t->op) {
            case OP_ADD:v=a+b;break;case OP_SUB:v=a-b;break;case OP_MUL:v=a*b;break;
            case OP_DIV:if(!b || (a==(uint64_t)INT64_MIN && b==UINT64_MAX)) {r.valid=0;}
                else v=(uint64_t)((int64_t)a/(int64_t)b);
                break;
            case OP_SHL:if((int64_t)b<0 || b>=64)r.valid=0;else v=a<<b;break;
            default:r.valid=0;
            }
            if(r.valid) put(&r.state,t->res,v);
            pc++;
            break;
        }
        if(!r.valid)break;
        if(pc>=tac_count) {r.terminated=1;break;}
    }
    if(!tac_count)r.terminated=1;
    return r;
}
static void check(const char *name,const char *input,int expect_sr,int expect_lftr) {
    CFG cfg={0};
    reset_tac_and_cfg(&cfg);
    if(parse_string(input)) {fprintf(stderr,"FAIL parsing %s\n",name);exit(1);}
    Result before=evaluate(5000);
    rebuild_cfg(&cfg);
    optimize_licm(&cfg);
    apply_strength_reduction_and_ive(&cfg);
    Result after=evaluate(5000);
    if(!before.valid || !after.valid || before.terminated!=after.terminated ||
       (before.terminated && before.steps==5000) || (after.steps==5000 && before.terminated)) {
        fprintf(stderr,"FAIL termination in %s\n",name);print_tac_program();exit(1);
    }
    for(size_t i=0;i<before.state.count;i++) {
        const char *var=before.state.cells[i].name;
        if(!strncmp(var,"__",2)) continue;
        uint64_t a=before.state.cells[i].value,b=get(&after.state,var);
        /* IVE intentionally deletes an IV only when its post-loop value is dead. */
        if(expect_lftr && !strcmp(var,"i")) continue;
        if(a!=b) {fprintf(stderr,"FAIL %s: %s before=%" PRIu64 " after=%" PRIu64 "\n",name,var,a,b);
            print_tac_program();exit(1);}
    }
    if(expect_sr) {
        int present=0;for(size_t i=0;i<tac_count;i++)
            if(tac_code[i].res && !strncmp(tac_code[i].res,"__sr_",5)) present=1;
        if(!present) {fprintf(stderr,"FAIL: SR missing in %s\n",name);exit(1);}
    }
    if(expect_lftr) {
        for(size_t i=0;i<tac_count;i++) if(tac_writes(tac_code+i,"i") || tac_reads(tac_code+i,"i")) {
            fprintf(stderr,"FAIL: primary IV not eliminated in %s\n",name);exit(1);
        }
    }
    cleanup(&before.state);cleanup(&after.state);
    reset_tac_and_cfg(&cfg);
    printf("PASS %s\n",name);
}
static void test_capacity(void) {
    CFG cfg={0};
    for(size_t i=0;i<1200;i++) add_tac_assign("super_very_long_identifier_over_32_characters_xyz","5");
    rebuild_cfg(&cfg);
    if(tac_count!=1200 || strcmp(tac_code[0].res,"super_very_long_identifier_over_32_characters_xyz"))abort();
    reset_tac_and_cfg(&cfg);
    for(size_t i=0;i<180;i++) {
        char buf[64];snprintf(buf,sizeof(buf),"L%zu",i);add_tac_label(buf);add_tac_assign("a","1");
    }
    rebuild_cfg(&cfg);
    if(cfg.block_count!=180)abort();
    Dominators d=compute_dominators(&cfg);
    LoopSet l=detect_loops(&cfg,&d);
    free_loops(&l);free_dominators(&d);reset_tac_and_cfg(&cfg);
    puts("PASS dynamic capacities");
}
static void test_parser_failures(void) {
    CFG cfg={0};
    const char *bad[]={"L1:\nx = @\n", "x = 1 +\n", "goto missing\n", "X:\nX:\n", "x = -\n",
                      "a = 999999999999999999999999999\n", "a = -9999999999999999999999999\n"};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        if(!parse_string(bad[i]) || tac_count) {fprintf(stderr,"FAIL malformed TAC accepted\n");exit(1);}
    }
    reset_tac_and_cfg(&cfg);puts("PASS parse failures and rollback");
}
static void grid_equivalence(void) {
    const int starts[]={-7,-1,0,1,6,13};
    const int deltas[]={-3,-2,-1,1,2,3};
    const int factors[]={1,2,8};
    char source[256];
    for(size_t s=0;s<sizeof(starts)/sizeof(*starts);s++)
        for(size_t d=0;d<sizeof(deltas)/sizeof(*deltas);d++)
            for(size_t f=0;f<sizeof(factors)/sizeof(*factors);f++) {
                int step=deltas[d],start=starts[s],bound=start+step*3;
                snprintf(source,sizeof(source),
                         "i = %d\nH:\nt = i * %d\ni = i %c %d\nif i %c %d goto H\nexit:\nz = t\n",
                         start,factors[f],step>0?'+':'-',step>0?step:-step,
                         step>0?'<':'>',bound);
                check("bounded differential",source,1,1);
            }
    puts("PASS 108 bounded differential programs");
}
int main(void) {
    test_capacity();test_parser_failures();
    check("self loop","L1:\ngoto L1\n",0,0);
    check("two latches","i = 0\nH:\ni = i + 1\nif i == 3 goto H\nif i < 5 goto H\nexit:\nz = i\n",0,0);
    check("LICM multi-block","a = 7\ni = 0\nH:\nif i == 1 goto B\nB:\nz = a + 9\ni = i + 1\nif i < 4 goto H\nexit:\nout = z\n",0,0);
    check("canonical SR+LFTR","i = 0\nH:\nt = i * 4\ni = i + 1\nif i < 10 goto H\nexit:\nz = t\n",1,1);
    check("negative step SR+LFTR","i = 9\nH:\nt = i * 8\ni = i - 2\nif i > 0 goto H\nexit:\nz = t\n",1,1);
    check("shift SR+LFTR","i = 1\nH:\nt = i << 3\ni = i + 1\nif i <= 6 goto H\nexit:\nz = t\n",1,1);
    check("safe LICM division","a = 18\ni = 0\nH:\ny = a / 3\ni = i + 1\nif i < 4 goto H\nexit:\nz = y\n",0,0);
    check("conditional division","i = 0\nH:\nif i == 2 goto Skip\ny = 50 / 2\nSkip:\ni = i + 1\nif i < 4 goto H\nexit:\nz = i\n",0,0);
    check("unreachable divide by zero","i = 0\nH:\nif i >= 0 goto Skip\ny = 50 / 0\nSkip:\ni = i + 1\nif i < 3 goto H\nexit:\nz = i\n",0,0);
    check("two outside entry edges","i = 0\nif x == 0 goto H\na = 7\ngoto H\nH:\nb = 5\ni = i + 1\nif i < 4 goto H\nexit:\nz = b\n",0,0);
    check("post-loop primary IV live","i = 0\nH:\nt = i * 4\ni = i + 1\nif i < 6 goto H\nexit:\nz = i\n",1,0);
    check("irreducible two-entry cycle","if flag == 1 goto B\nA:\na = 2\ngoto B\nB:\nb = 3\nif flag == 0 goto A\nend:\nc = a + b\n",0,0);
    check("aliasing conflicting defs","i = 0\na = 7\nH:\nx = a + 5\na = a + 1\nx = a + 2\ni = i + 1\nif i < 4 goto H\nexit:\nz = x\n",0,0);
    check("nested loops","outer = 0\na = 8\nOUT:\ni = 0\nIN:\nt = a + 3\ni = i + 1\nif i < 3 goto IN\nouter = outer + 1\nif outer < 2 goto OUT\nfinish:\nz = t\n",0,0);
    check("zero-step blocked","i = 0\nH:\nt = i * 4\ni = i + 0\nif i < 1 goto H\n",0,0);
    check("multiblock SR","i = 0\nH:\nt = i * 4\ngoto Update\nUpdate:\ni = i + 1\nif i < 5 goto H\nexit:\nz = t\n",1,1);
    grid_equivalence();
    puts("ALL TESTS PASSED");return 0;
}
