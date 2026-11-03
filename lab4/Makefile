CC     = gcc
CFLAGS = -Wall -Wextra -O2 -g
SRC    = src

TARGET = search

all: $(TARGET)

$(TARGET): $(SRC)/main.c
	$(CC) $(CFLAGS) -o $@ $(SRC)/main.c

clean:
	rm -f $(TARGET) $(TARGET).exe

.PHONY: all clean
