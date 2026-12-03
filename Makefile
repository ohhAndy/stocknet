# stocknet: C++20 CLI on PostgreSQL via libpqxx.
# Set PG_HOME for a PostgreSQL install elsewhere: make PG_HOME=/usr/local/pgsql

CXX      := g++
PG_HOME  ?= /data/pg19

CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++20 -Wall -Wextra -Wpedantic -MMD -MP
CPPFLAGS += -I$(PG_HOME)/include
LDFLAGS  += -L$(PG_HOME)/lib -Wl,-rpath,$(PG_HOME)/lib
LDLIBS   += -lpqxx -lpq

SRCS   = $(wildcard src/*.cpp src/ui/*.cpp src/db/*.cpp)
OBJS   = $(SRCS:src/%.cpp=build/%.o)
DEPS   = $(OBJS:.o=.d)
TARGET = bin/stocknet

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJS) | bin
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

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
