CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -O2

TARGET = lc3-vm
SOURCES = main.c vm.c
HEADERS = vm.h

OBJECTS = $(SOURCES:.c=.o)

$(TARGET): $(OBJECTS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJECTS)

%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJECTS) $(TARGET)

.PHONY: clean
