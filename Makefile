CXX := g++
CXXFLAGS := -std=c++11 -O2 -Wall -Wextra
SHELL := /bin/sh
PYTHON ?= python

ifeq ($(OS),Windows_NT)
LDLIBS += -lws2_32
endif

MKDIR_P = $(PYTHON) -c "import os, sys; os.makedirs(r'$(1)', exist_ok=True)"

TARGET := dslc
SRCS := src/main.cpp src/lexer.cpp src/parser.cpp src/ast.cpp src/interp.cpp src/preprocess.cpp src/typecheck.cpp
OBJDIR := build/obj
OBJS := $(addprefix $(OBJDIR)/,$(SRCS:.cpp=.o))
DEPS := $(OBJS:.o=.d)

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

$(OBJDIR)/%.o: %.cpp
	$(call MKDIR_P,$(dir $@))
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

test: $(TARGET)
	./run_tests.sh

clean:
	rm -f $(TARGET) $(TARGET).exe
	rm -rf $(OBJDIR)

-include $(DEPS)
