# Offline test for the firmware's own JPEG decoder.
#
# The desktop simulator decodes the basemap with libjpeg, so the watch's
# TJpgDec path is never exercised offline. That is exactly how a broken
# decoder reached the watch without the test suite noticing: the watch
# refused every basemap while the simulator happily decoded the same file.
#
# This builds the firmware's real decoder (device_jpeg.cpp + the vendored
# tjpgd.c) and compares it against libjpeg, pixel by pixel.
#
#   make            build and run the test
#   make clean

CXX      ?= g++
CC       ?= gcc
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra \
             -I../../firmware/stubs -I../../firmware/src -I../../firmware/src/hw
CFLAGS   ?= -std=gnu11 -O2 -Wall -Wextra
LDLIBS   ?= -ljpeg

TEST_SRC := ../../firmware/tests/jpeg_decode_test.cpp
FW_SRC   := ../../firmware/src/hw/device_jpeg.cpp
TJPGD    := ../../firmware/src/hw/tjpgd.c

.PHONY: all run clean

all: run

build:
	@mkdir -p build

# TJpgDec is C, not C++, and it is vendored verbatim, so it is compiled as C
# here - exactly as the ESP32 build compiles it.
build/tjpgd.o: $(TJPGD) | build
	$(CC) $(CFLAGS) -c $< -o $@

build/jpeg_decode_test: $(TEST_SRC) $(FW_SRC) build/tjpgd.o | build
	$(CXX) $(CXXFLAGS) -o $@ $(TEST_SRC) $(FW_SRC) build/tjpgd.o $(LDLIBS)

run: build/jpeg_decode_test
	./build/jpeg_decode_test

clean:
	rm -rf build
