#include "tac.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CFG cfg;
static const char *preset1=
    "i = 0\nn = 100\na = 10\nL2:\nt1 = i * 4\nb = a + 5\ni = i + 1\nif i < n goto L2\nL3:\n";
static const char *preset2=
    "i = 0\nlim = 50\nloop_hdr:\nx = 100 / 2\nt2 = i * 8\ny = x + 20\ni = i + 1\nif i < lim goto loop_hdr\nexit:\n";
static void report_cfg(void) {
    rebuild_cfg(&cfg);
    Dominators dom=compute_dominators(&cfg);
    LoopSet loops=detect_loops(&cfg,&dom);
    print_basic_blocks(&cfg);
    print_dominators(&cfg,&dom);
    print_loops(&cfg,&loops);
    free_dominators(&dom);free_loops(&loops);
}
static int load(const char *code) {
    reset_tac_and_cfg(&cfg);
    if(parse_string(code)) {puts("Invalid TAC input. Existing program cleared.");return 0;}
    rebuild_cfg(&cfg);return 1;
}
static void custom_input(void) {
    printf("Enter TAC lines; type END alone to finish:\n");
    char *line=NULL,*buf=NULL;size_t linecap=0,used=0,cap=0;
    while(getline(&line,&linecap,stdin)>0) {
        if(!strcmp(line,"END\n")||!strcmp(line,"END")||!strcmp(line,"end\n")) break;
        size_t n=strlen(line);
        if(used+n+1>cap) {
            size_t next=cap?cap:256;
            while(next<used+n+1) {if(next>SIZE_MAX/2) abort();next*=2;}
            char *grown=realloc(buf,next);if(!grown) abort();buf=grown;cap=next;
        }
        memcpy(buf+used,line,n);used+=n;buf[used]=0;
    }
    free(line);
    if(buf && used) {if(load(buf)) puts("TAC loaded.");}
    else puts("No input supplied.");
    free(buf);
}
static void optimize_all(void) {
    optimize_licm(&cfg);
    apply_strength_reduction_and_ive(&cfg);
    print_tac_program();
}
int main(int argc,char **argv) {
    if(argc>1) {
        FILE *fp=fopen(argv[1],"rb");
        if(!fp) {perror(argv[1]);return 1;}
        char *src=NULL;size_t len=0,cap=0;int c;
        while((c=fgetc(fp))!=EOF) {
            if(len+2>cap) {size_t nc=cap?cap*2:4096;
                if(nc<cap) abort();
                char *p=realloc(src,nc);
                if(!p) abort();
                src=p;cap=nc;}
            src[len++]=(char)c;
        }
        fclose(fp);
        if(!src) src=calloc(1,1);else src[len]=0;
        int okay=load(src);free(src);
        if(!okay) {reset_tac_and_cfg(&cfg);return 1;}
        optimize_all();reset_tac_and_cfg(&cfg);return 0;
    }
    load(preset1);
    for(;;) {
        puts("\nTAC optimizer: 1 preset1 | 2 preset2 | 3 custom | 4 show TAC | 5 CFG & analysis | 6 LICM | 7 SR/LFTR/IVE | 8 full pipeline | 0 exit");
        printf("Choice: ");fflush(stdout);
        char choice[64];if(!fgets(choice,sizeof(choice),stdin)) break;
        switch(atoi(choice)) {
        case 1:load(preset1);print_tac_program();break;
        case 2:load(preset2);print_tac_program();break;
        case 3:custom_input();break;
        case 4:print_tac_program();break;
        case 5:report_cfg();break;
        case 6:optimize_licm(&cfg);print_tac_program();break;
        case 7:apply_strength_reduction_and_ive(&cfg);print_tac_program();break;
        case 8:optimize_all();break;
        case 0:reset_tac_and_cfg(&cfg);return 0;
        default:puts("Invalid selection.");
        }
    }
    reset_tac_and_cfg(&cfg);return 0;
}
