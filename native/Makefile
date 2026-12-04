.DEFAULT_GOAL := watch_sim

# Desktop simulator for the M5Stack StopWatch navigation firmware.
#
#   make            build ./watch_sim
#   make clean
#
# The simulator links the same core/ sources the firmware compiles, plus
# libpng (PNG output) and libjpeg (decoding the Static Maps basemap).

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -I../include -I../core
LDLIBS   ?= -lpng -ljpeg -lz

# The transport is plain BSD sockets; on Windows that is Winsock, which lives
# in its own library.
UNAME_S := $(shell uname -s)
ifneq (,$(findstring MINGW,$(UNAME_S)))
LDLIBS += -lws2_32
endif
ifneq (,$(findstring MSYS,$(UNAME_S)))
LDLIBS += -lws2_32
endif
ifneq (,$(findstring CYGWIN,$(UNAME_S)))
LDLIBS += -lws2_32
endif

CORE_SRC := ../core/geo.cpp ../core/raster.cpp ../core/tpath.cpp ../core/nav_model.cpp \
            ../core/tpath_transport.cpp
SIM_SRC  := main_native.cpp renderer.cpp

OBJ := $(patsubst %.cpp,build/%.o,$(notdir $(CORE_SRC) $(SIM_SRC)))

VPATH := ../core:.

build:
	@mkdir -p build

HEADERS := ../include/trip_path_protocol.h ../core/geo.h ../core/tpath.h \
           ../core/nav_model.h ../core/tpath_transport.h ../core/font5x7.h \
           ../core/raster.h renderer.h

build/%.o: %.cpp $(HEADERS) | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

watch_sim: $(OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

clean:
	rm -rf build watch_sim

.PHONY: clean
