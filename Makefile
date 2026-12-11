CC ?= cc
CFLAGS ?= -std=gnu11 -O2 -g -Wall -Wextra -Wpedantic
LDFLAGS ?=
ifeq ($(USE_FLEX),1)
PARSER = parser_generated.c parser.tab.c lex.yy.c
parser.tab.c: parser.y tac.h
	bison -d -o parser.tab.c parser.y
parser.tab.h: parser.tab.c
	@test -f parser.tab.h
lex.yy.c: lexer.l parser.tab.h
	flex -o lex.yy.c lexer.l
else
PARSER = parser_fallback.c
endif
COMMON = tac.c optimizer.c $(PARSER)
all: loop_optimizer test_runner fuzzer
loop_optimizer: main.c $(COMMON) tac.h
	$(CC) $(CFLAGS) main.c $(COMMON) $(LDFLAGS) -o $@
test_runner: test_runner.c $(COMMON) tac.h
	$(CC) $(CFLAGS) test_runner.c $(COMMON) $(LDFLAGS) -o $@
fuzzer: fuzzer.c $(COMMON) tac.h
	$(CC) $(CFLAGS) fuzzer.c $(COMMON) $(LDFLAGS) -o $@
test: test_runner
	./test_runner
fuzz: fuzzer
	./fuzzer 4000
sanitize:
	$(MAKE) clean
	$(MAKE) CFLAGS='-std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer' LDFLAGS='-fsanitize=address,undefined'
	./test_runner
	./fuzzer 500
# Regenerate Flex/Bison sources for projects integrating the generated frontend.
# The default portable parser mirrors the grammar and needs no generators.
generate:
	bison -d -o parser.tab.c parser.y
	flex -o lex.yy.c lexer.l
clean:
	rm -f loop_optimizer test_runner fuzzer *.o
.PHONY: all clean test fuzz sanitize generate
