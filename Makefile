CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic
CPPFLAGS ?=
LDFLAGS ?=
LDLIBS ?= -pthread

BIN_DIR := bin
SERVER := $(BIN_DIR)/campusnet-server
AGENT := $(BIN_DIR)/campusnet-agent

.PHONY: all clean test

all: $(SERVER) $(AGENT)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(SERVER): server/src/server.c | $(BIN_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS) $(LDLIBS)

$(AGENT): agent/src/agent.c | $(BIN_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS)

test: all
	sh ./scripts/smoke-test.sh

clean:
	rm -rf $(BIN_DIR)
