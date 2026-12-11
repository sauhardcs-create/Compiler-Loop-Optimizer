%{
#include <stdlib.h>
#include <string.h>
#include "tac.h"
#include "parser.tab.h"
static int source_line=1, source_col=1;
void lexer_reset_location(void) {source_line=1;source_col=1;}
#define YY_USER_ACTION do { \
    yylloc.first_line=source_line; yylloc.first_column=source_col; \
    for(int j=0;j<yyleng;j++) {if(yytext[j]=='\n') {source_line++;source_col=1;}else source_col++;} \
    yylloc.last_line=source_line;yylloc.last_column=source_col; \
} while(0);
%}
%option noyywrap nounput noinput
%%
[ \t\r\n]+             { /* tracked by YY_USER_ACTION */ }
"if"                   { return IF; }
"goto"                 { return GOTO; }
"<<"                   { return SHL; }
"=="                   { return EQ; }
"!="                   { return NE; }
"<="                   { return LE; }
">="                   { return GE; }
"<"                    { return LT; }
">"                    { return GT; }
"="                    { return ASSIGN; }
"+"                    { return PLUS; }
"-"                    { return MINUS; }
"*"                    { return MULT; }
"/"                    { return DIV; }
":"                    { return COLON; }
[a-zA-Z_][a-zA-Z0-9_]* { yylval.str=tac_strdup(yytext);return IDENT; }
[0-9]+                 { yylval.str=tac_strdup(yytext);return NUMBER; }
.                      { return INVALID; }
%%
