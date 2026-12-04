# Makefile for the portable core unit tests.
#
#   make            build and run
#   make build      build only
#
# SPDX-License-Identifier: MIT

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -Wshadow -I../include -I../core
LDFLAGS  ?=

BUILD := build
BIN   := $(BUILD)/core_tests
SRCS  := core_tests.cpp ../core/geo.cpp ../core/tpath.cpp ../core/nav_model.cpp ../core/raster.cpp

.PHONY: all build run clean

all: run

build: $(BIN)

$(BIN): $(SRCS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@ $(LDFLAGS)

run: $(BIN)
	@$(BIN)

clean:
	rm -rf $(BUILD)
