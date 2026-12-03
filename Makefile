# stocknet — C++20 CLI on PostgreSQL via libpqxx
#
# Override paths on the command line if your install differs, e.g.
#   make PG_HOME=/usr/local/pgsql

CXX      := g++
PG_HOME  ?= /data/pg19

CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++20 -Wall -Wextra -Wpedantic -MMD -MP
CPPFLAGS += -I$(PG_HOME)/include
LDFLAGS  += -L$(PG_HOME)/lib -Wl,-rpath,$(PG_HOME)/lib
LDLIBS   += -lpqxx -lpq

# main.cpp plus the ui/ and db/ layers. Objects mirror the folders under build/.
SRCS   = $(wildcard src/*.cpp src/ui/*.cpp src/db/*.cpp)
OBJS   = $(SRCS:src/%.cpp=build/%.o)
DEPS   = $(OBJS:.o=.d)
TARGET = bin/stocknet

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJS) | bin
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# -Isrc lets every file include headers by their path from src/, e.g. "db/db.hpp".
build/%.o: src/%.cpp
	@mkdir -p $(@D)
	$(CXX) -Isrc $(CPPFLAGS) $(CXXFLAGS) -c -o $@ $<

bin:
	mkdir -p $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -rf build bin

-include $(DEPS)
