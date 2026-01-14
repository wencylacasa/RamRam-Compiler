CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c11
SRC = src/main.c src/lexer.c src/parser.c src/ast.c src/jit.c
OBJ = $(SRC:.c=.o)
TARGET = ramram

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJ) $(TARGET)

test: $(TARGET)
	./$(TARGET) test.ram
