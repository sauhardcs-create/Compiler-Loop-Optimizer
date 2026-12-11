#include "tac.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
/* Deterministic grammar-aware fuzzing + intentionally malformed inputs. */
static uint64_t seed=0x6a09e667f3bcc909ULL;
static unsigned rnd(void) {seed^=seed<<13;seed^=seed>>7;seed^=seed<<17;return (unsigned)(seed>>16);}
static void emit(char **p,size_t *left,const char *fmt,unsigned a,unsigned b) {
    if(*left<128) return;
    int n=snprintf(*p,*left,fmt,a,b);
    if(n<0 || (size_t)n>=*left) abort();
    *p+=n;*left-=(size_t)n;
}
int main(int argc,char **argv) {
    unsigned rounds=argc>1?(unsigned)strtoul(argv[1],NULL,10):2000;
    CFG cfg={0};
    unsigned valid=0,invalid=0;
    for(unsigned iter=0;iter<rounds;iter++) {
        reset_tac_and_cfg(&cfg);
        size_t len=4096+(rnd()%20000);
        char *source=calloc(len,1);if(!source) abort();
        char *p=source;size_t left=len;
        /* Force substantial valid coverage; otherwise random junk would stop
           at the first syntax error without exercising the optimizer. */
        if(iter%3==0) {
            unsigned initial=rnd()%20, bound=initial+2+rnd()%30, factor=1u << (1+rnd()%5);
            emit(&p,&left,"i = %u\nH:\n",initial,0);
            emit(&p,&left,"t = i * %u\n",factor,0);
            if(rnd()%2) emit(&p,&left,"goto BODY\nBODY:\n",0,0);
            emit(&p,&left,"i = i + 1\nif i < %u goto H\nexit:\nz = t\n",bound,0);
        } else if(iter%3==1) {
            unsigned lines=10+rnd()%150;
            for(unsigned j=0;j<lines;j++) {
                /* Valid, acyclic, many-block basic blocks and arithmetic. */
                emit(&p,&left,"L%u:\n",j,0);
                emit(&p,&left,"v%u = %u\n",rnd()%40,rnd()%100);
                emit(&p,&left,"v%u = v%u + 3\n",rnd()%40,rnd()%40);
            }
        } else {
            unsigned lines=10+rnd()%150;
            for(unsigned j=0;j<lines;j++) {
            unsigned op=rnd()%12;
            switch(op) {
            case 0:emit(&p,&left,"L%u:\n",j,0);break;
            case 1:emit(&p,&left,"v%u = %u\n",rnd()%40,rnd()%100);break;
            case 2:emit(&p,&left,"v%u = v%u + 2\n",rnd()%40,rnd()%40);break;
            case 3:emit(&p,&left,"v%u = v%u - 3\n",rnd()%40,rnd()%40);break;
            case 4:emit(&p,&left,"v%u = v%u * 4\n",rnd()%40,rnd()%40);break;
            case 5:emit(&p,&left,"v%u = v%u << 2\n",rnd()%40,rnd()%40);break;
            case 6:emit(&p,&left,"v%u = v%u / 0\n",rnd()%40,rnd()%40);break;
            case 7:emit(&p,&left,"if v%u < 10 goto L%u\n",rnd()%40,rnd()%(j+1));break;
            case 8:emit(&p,&left,"goto L%u\n",rnd()%(j+1),0);break;
            case 9:emit(&p,&left,"v%u = -%u\n",rnd()%40,rnd()%90);break;
            case 10:emit(&p,&left,"??? v%u @ %u\n",rnd()%40,rnd()%50);break;
            default:emit(&p,&left,"v%u =\n",rnd()%40,0);break;
            }
            }
        }
        if(!parse_string(source)) {
            valid++;
            rebuild_cfg(&cfg);
            Dominators d=compute_dominators(&cfg);
            LoopSet loops=detect_loops(&cfg,&d);
            free_loops(&loops);free_dominators(&d);
            optimize_licm(&cfg);
            apply_strength_reduction_and_ive(&cfg);
            rebuild_cfg(&cfg);
        } else if(tac_count) {fprintf(stderr,"Parser was not transactional\n");abort();}
        else invalid++;
        free(source);
    }
    reset_tac_and_cfg(&cfg);
    printf("Fuzzer completed %u iterations (%u valid, %u invalid) without a crash.\n",rounds,valid,invalid);
    return 0;
}
