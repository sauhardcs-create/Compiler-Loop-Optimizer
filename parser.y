%code requires {
#include "tac.h"
}
%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tac.h"
int yylex(void);
void yyerror(const char *s);
%}
%define parse.error detailed
%locations
%union { char *str; OpType op; }
%token <str> IDENT NUMBER
%token IF GOTO ASSIGN PLUS MINUS MULT DIV SHL LT LE GT GE EQ NE COLON INVALID
%type <str> operand
%type <op> relop arithop
%destructor { free($$); } <str>
%%
program: %empty | program statement ;
statement:
    IDENT COLON { add_tac_label($1); free($1); }
  | IDENT ASSIGN operand { add_tac_assign($1,$3); free($1);free($3); }
  | IDENT ASSIGN operand arithop operand { add_tac_binary($1,$3,$4,$5);free($1);free($3);free($5); }
  | GOTO IDENT { add_tac_goto($2);free($2); }
  | IF operand relop operand GOTO IDENT { add_tac_if_goto($2,$3,$4,$6);free($2);free($4);free($6); }
  ;
operand: IDENT {$$=$1;}
  | NUMBER { if(!tac_is_number($1,NULL)) {free($1);YYERROR;} $$=$1; }
  | MINUS NUMBER { size_t n=strlen($2);$$=malloc(n+2);if(!$$) YYABORT;
                   $$[0]='-';memcpy($$+1,$2,n+1);free($2);
                   if(!tac_is_number($$,NULL)) {free($$);YYERROR;} };
relop: LT {$$=OP_LT;} | LE {$$=OP_LE;} | GT {$$=OP_GT;}
      | GE {$$=OP_GE;} | EQ {$$=OP_EQ;} | NE {$$=OP_NE;};
arithop: PLUS {$$=OP_ADD;} | MINUS {$$=OP_SUB;} | MULT {$$=OP_MUL;}
        | DIV {$$=OP_DIV;} | SHL {$$=OP_SHL;};
%%
void yyerror(const char *s) {
    fprintf(stderr,"Parse error at %d:%d: %s\n", yylloc.first_line,yylloc.first_column,s);
}
