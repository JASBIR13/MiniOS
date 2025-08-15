# Compiler and flags
CC = gcc
CFLAGS = -Wall -Wextra -O2 -Iinclude

# Source files
SRC = src/main.c \
      src/allocator.c \
      src/ping.c \
      src/encryptor.c \
      src/webserver.c \
      src/vm_simulator.c

# Object files
OBJ = $(SRC:.c=.o)

# Target executable
TARGET = minios

# Default target
all: $(TARGET)

# Link executable
$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ -lm

# Compile .c to .o
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Clean build artifacts
clean:
	rm -f $(OBJ) $(TARGET)

.PHONY: all clean
