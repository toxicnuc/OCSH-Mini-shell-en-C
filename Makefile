CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -pedantic
SOURCES = code/ocsh.c code/commandes.c code/execution.c code/pipelines.c \
          code/analyse.c code/script.c

ocsh: $(SOURCES) code/ocsh.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

.PHONY: clean
clean:
	rm -f ocsh
