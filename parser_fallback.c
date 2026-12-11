/* Portable handwritten parser used when Flex/Bison are not installed.
 * Mirrors parser.y grammar; token storage is always released on failure. */
#include "tac.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { T_END, T_IDENT, T_NUMBER, T_IF, T_GOTO, T_EQSIGN,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_SHL, T_COLON,
    T_LT, T_LE, T_GT, T_GE, T_EQ, T_NE, T_INVALID } Kind;
typedef struct { Kind kind; char *s; size_t line, col; } Token;
typedef struct { const char *src; size_t pos, line, col; Token tok; int failed; } Parser;
static void advance(Parser *p) {
    char c=p->src[p->pos++];
    if(c=='\n') {p->line++; p->col=1;} else p->col++;
}
static void next(Parser *p) {
    free(p->tok.s); memset(&p->tok,0,sizeof(p->tok));
    while(p->src[p->pos] && isspace((unsigned char)p->src[p->pos])) advance(p);
    p->tok.line=p->line; p->tok.col=p->col;
    unsigned char c=(unsigned char)p->src[p->pos];
    if(!c) {p->tok.kind=T_END; return;}
    size_t start=p->pos;
    if(isalpha(c)||c=='_') {
        do {advance(p);c=(unsigned char)p->src[p->pos];} while(isalnum(c)||c=='_');
        p->tok.kind=T_IDENT;
    } else if(isdigit(c)) {
        do {advance(p);c=(unsigned char)p->src[p->pos];} while(isdigit(c));
        p->tok.kind=T_NUMBER;
    } else {
        advance(p);
        switch(c) {
        case '=': p->tok.kind=(p->src[p->pos]=='=')?T_EQ:T_EQSIGN; break;
        case '!': p->tok.kind=(p->src[p->pos]=='=')?T_NE:T_INVALID; break;
        case '<': p->tok.kind=(p->src[p->pos]=='=')?T_LE:(p->src[p->pos]=='<'?T_SHL:T_LT);break;
        case '>': p->tok.kind=(p->src[p->pos]=='=')?T_GE:T_GT;break;
        case '+': p->tok.kind=T_PLUS;break;
        case '-': p->tok.kind=T_MINUS;break;
        case '*': p->tok.kind=T_STAR;break;
        case '/': p->tok.kind=T_SLASH;break;
        case ':': p->tok.kind=T_COLON;break;
        default: p->tok.kind=T_INVALID;break;
        }
        if((p->tok.kind==T_EQ||p->tok.kind==T_NE||p->tok.kind==T_LE||p->tok.kind==T_GE||p->tok.kind==T_SHL) && p->pos==start+1) advance(p);
    }
    size_t len=p->pos-start;
    p->tok.s=malloc(len+1); if(!p->tok.s) abort();
    memcpy(p->tok.s,p->src+start,len);p->tok.s[len]=0;
    if(p->tok.kind==T_IDENT) {
        if(strcmp(p->tok.s,"if")==0) p->tok.kind=T_IF;
        if(strcmp(p->tok.s,"goto")==0) p->tok.kind=T_GOTO;
    }
}
static void fail(Parser *p, const char *why) {
    if(!p->failed) fprintf(stderr,"Parse error at %zu:%zu: %s (token '%s')\n",
        p->tok.line,p->tok.col,why,p->tok.s?p->tok.s:"<eof>");
    p->failed=1;
}
static int take(Parser *p, Kind k, const char *expect) {
    if(p->tok.kind!=k) {fail(p,expect);return 0;}
    next(p);return 1;
}
static char *operand(Parser *p) {
    int negative=0;
    if(p->tok.kind==T_MINUS) {negative=1;next(p);}
    if(p->tok.kind!=T_NUMBER && (p->tok.kind!=T_IDENT || negative)) {
        fail(p,"expected operand");return NULL;
    }
    size_t n=strlen(p->tok.s);
    char *v=malloc(n+2); if(!v) abort();
    if(negative) {v[0]='-';strcpy(v+1,p->tok.s);} else strcpy(v,p->tok.s);
    if((negative || p->tok.kind==T_NUMBER) && !tac_is_number(v,NULL)) {
        fail(p,"integer outside signed 64-bit range");free(v);return NULL;
    }
    next(p);return v;
}
static int relation(Kind k, OpType *op) {
    switch(k) {
    case T_LT:*op=OP_LT;return 1; case T_LE:*op=OP_LE;return 1;
    case T_GT:*op=OP_GT;return 1; case T_GE:*op=OP_GE;return 1;
    case T_EQ:*op=OP_EQ;return 1; case T_NE:*op=OP_NE;return 1;
    default:return 0;
    }
}
static int statement(Parser *p) {
    char *r=NULL,*a=NULL,*b=NULL,*label=NULL;
    if(p->tok.kind==T_IDENT) {
        r=tac_strdup(p->tok.s);next(p);
        if(p->tok.kind==T_COLON) {next(p);add_tac_label(r);goto done;}
        if(!take(p,T_EQSIGN,"expected '=' or ':'")) goto done;
        a=operand(p); if(p->failed) goto done;
        OpType op=OP_ASSIGN;
        if(p->tok.kind==T_PLUS) op=OP_ADD;
        else if(p->tok.kind==T_MINUS) op=OP_SUB;
        else if(p->tok.kind==T_STAR) op=OP_MUL;
        else if(p->tok.kind==T_SLASH) op=OP_DIV;
        else if(p->tok.kind==T_SHL) op=OP_SHL;
        if(op!=OP_ASSIGN) {next(p);b=operand(p); if(p->failed) goto done;add_tac_binary(r,a,op,b);}
        else add_tac_assign(r,a);
    } else if(p->tok.kind==T_GOTO) {
        next(p);if(p->tok.kind!=T_IDENT) {fail(p,"expected jump label");goto done;}
        label=tac_strdup(p->tok.s);next(p);add_tac_goto(label);
    } else if(p->tok.kind==T_IF) {
        next(p);a=operand(p);if(p->failed) goto done;
        OpType rel;
        if(!relation(p->tok.kind,&rel)) {fail(p,"expected comparison operator");goto done;}
        next(p);b=operand(p);if(p->failed) goto done;
        if(!take(p,T_GOTO,"expected 'goto'")) goto done;
        if(p->tok.kind!=T_IDENT) {fail(p,"expected branch label");goto done;}
        label=tac_strdup(p->tok.s);next(p);add_tac_if_goto(a,rel,b,label);
    } else fail(p,"expected a TAC statement");
done:
    free(r);free(a);free(b);free(label);return !p->failed;
}
int parse_string(const char *input) {
    if(!input) return 1;
    Parser p={0};p.src=input;p.line=p.col=1;
    size_t before=tac_count;
    next(&p);
    while(p.tok.kind!=T_END && !p.failed) statement(&p);
    free(p.tok.s);
    if(p.failed) {tac_truncate(before);return 1;}
    /* Reject missing/duplicate branch targets as a program, not as a crash. */
    for(size_t i=before;i<tac_count;i++) if(tac_code[i].op==OP_LABEL) {
        for(size_t j=0;j<i;j++) if(tac_code[j].op==OP_LABEL &&
            strcmp(tac_code[j].label,tac_code[i].label)==0) {
            fprintf(stderr,"Duplicate label: %s\n",tac_code[i].label);
            tac_truncate(before);return 1;
        }
    }
    for(size_t i=before;i<tac_count;i++) if(tac_code[i].op==OP_GOTO || tac_code[i].op==OP_IF_GOTO) {
        int found=0;
        for(size_t j=0;j<tac_count;j++) if(tac_code[j].op==OP_LABEL &&
            strcmp(tac_code[j].label,tac_code[i].label)==0) {found=1;break;}
        if(!found) {fprintf(stderr,"Undefined label: %s\n",tac_code[i].label);
            tac_truncate(before);return 1;}
    }
    return 0;
}
