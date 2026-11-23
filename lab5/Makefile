CC     = gcc
CFLAGS = -Wall -Wextra -O2 -g
SRC    = src

TARGETS = program1 program2
LIBS    = libcontract1.so libcontract2.so

all: $(LIBS) $(TARGETS)

libcontract1.so: $(SRC)/implementation1.c $(SRC)/contracts.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(SRC)/implementation1.c -lm

libcontract2.so: $(SRC)/implementation2.c $(SRC)/contracts.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(SRC)/implementation2.c -lm

program1: $(SRC)/main1.c $(SRC)/program.c $(SRC)/program.h $(SRC)/contracts.h libcontract1.so
	$(CC) $(CFLAGS) -o $@ $(SRC)/main1.c $(SRC)/program.c -L. -lcontract1 -Wl,-rpath,'$$ORIGIN'

program2: $(SRC)/main2.c $(SRC)/program.c $(SRC)/program.h
	$(CC) $(CFLAGS) -o $@ $(SRC)/main2.c $(SRC)/program.c -ldl

clean:
	rm -f $(TARGETS) $(LIBS)

.PHONY: all clean
