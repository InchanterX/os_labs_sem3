CC     = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2 -g
SRC    = src
LDLIBS = -lzmq

all: controller node

controller: $(SRC)/controller.c $(SRC)/common.c $(SRC)/common.h
	$(CC) $(CFLAGS) -o $@ $(SRC)/controller.c $(SRC)/common.c $(LDLIBS)

node: $(SRC)/node.c $(SRC)/worker.c $(SRC)/common.c $(SRC)/common.h
	$(CC) $(CFLAGS) -o $@ $(SRC)/node.c $(SRC)/worker.c $(SRC)/common.c $(LDLIBS)

report:
	cd report && xelatex -interaction=nonstopmode -halt-on-error lab6-8.tex

clean:
	rm -f controller node report/*.aux report/*.log report/*.out

.PHONY: all report clean
