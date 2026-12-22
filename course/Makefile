CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2 -g
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
SRC = src

all: server client storage

server client: %: $(SRC)/%.c $(SRC)/common.c $(SRC)/common.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(SRC)/$@.c $(SRC)/common.c $(LDFLAGS) -lzmq

server: | storage

storage: $(SRC)/storage.c $(SRC)/common.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(SRC)/storage.c $(LDFLAGS) -lsqlite3

report:
	cd report && xelatex -interaction=nonstopmode -halt-on-error course.tex

clean:
	rm -f server client storage report/*.aux report/*.log report/*.out

.PHONY: all report clean
