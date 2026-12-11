/* Alternate driver for regenerating the Flex/Bison frontend. */
#include "tac.h"
#include <stdio.h>
#include <string.h>
typedef struct yy_buffer_state *YY_BUFFER_STATE;
extern YY_BUFFER_STATE yy_scan_string(const char *);
extern void yy_delete_buffer(YY_BUFFER_STATE);
extern void lexer_reset_location(void);
extern int yyparse(void);
int parse_string(const char *input) {
    if(!input) return 1;
    size_t before=tac_count;
    lexer_reset_location();
    YY_BUFFER_STATE buffer=yy_scan_string(input);
    if(!buffer) return 1;
    int failure=yyparse();
    yy_delete_buffer(buffer);
    if(!failure) {
        for(size_t i=before;i<tac_count;i++) if(tac_code[i].op==OP_LABEL) {
            for(size_t j=0;j<i;j++) if(tac_code[j].op==OP_LABEL &&
                !strcmp(tac_code[i].label,tac_code[j].label)) {
                fprintf(stderr,"Duplicate label: %s\n",tac_code[i].label);failure=1;break;
            }
            if(failure) break;
        }
        for(size_t i=before;i<tac_count && !failure;i++)
            if(tac_code[i].op==OP_GOTO || tac_code[i].op==OP_IF_GOTO) {
                int found=0;
                for(size_t j=0;j<tac_count;j++)
                    if(tac_code[j].op==OP_LABEL && !strcmp(tac_code[i].label,tac_code[j].label)) {found=1;break;}
                if(!found) {fprintf(stderr,"Undefined label: %s\n",tac_code[i].label);failure=1;}
            }
    }
    if(failure) tac_truncate(before);
    return failure;
}
