CC ?= cc
NATIVE := $(shell $(CC) -march=native -E -x c /dev/null >/dev/null 2>&1 && echo -march=native)
CFLAGS ?= -O3 $(NATIVE)
CFLAGS += -std=c11 -Wall -Wextra
LDLIBS = -lm

HEADERS = $(wildcard src/*.h)
OBJECTS = $(patsubst src/%.c,build/%.o,$(wildcard src/*.c))
CORPUS = data/tinyshakespeare.txt
CORPUS_URL = https://raw.githubusercontent.com/karpathy/char-rnn/master/data/tinyshakespeare/input.txt

.PHONY: all train test clean

all: llm

llm: $(OBJECTS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

build/%.o: src/%.c $(HEADERS) | build
	$(CC) $(CFLAGS) -c $< -o $@

build/test_llm: tests/test_llm.c $(filter-out build/main.o,$(OBJECTS)) $(HEADERS)
	$(CC) $(CFLAGS) $(filter %.c %.o,$^) -o $@ $(LDLIBS)

build data:
	mkdir -p $@

$(CORPUS): | data
	curl -fsSL $(CORPUS_URL) -o $@

merges.bin: $(CORPUS) | llm
	./llm bpe $(CORPUS) $@

train: llm merges.bin
	./llm train $(CORPUS) merges.bin

test: build/test_llm
	./build/test_llm

clean:
	rm -rf build llm
