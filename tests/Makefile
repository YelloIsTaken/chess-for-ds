# Host-side unit tests (run on a PC, no DS needed): make -C tests
CC      ?= cc
CFLAGS  ?= -O2 -g -Wall -Wextra -fsanitize=address,undefined
SRC     := ../source

all: run

test_chess: test_chess.c $(SRC)/chess/chess.c
	$(CC) $(CFLAGS) -I$(SRC) -o $@ $^
test_engine: test_engine.c $(SRC)/chess/chess.c $(SRC)/chess/engine.c
	$(CC) $(CFLAGS) -I$(SRC) -o $@ $^
test_net: test_net.c $(SRC)/net/json.c $(SRC)/net/http.c
	$(CC) $(CFLAGS) -I$(SRC) -o $@ $^

run: test_chess test_engine test_net
	./test_chess
	./test_engine
	./test_net

clean:
	rm -f test_chess test_engine test_net

.PHONY: all run clean
