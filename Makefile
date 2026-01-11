CXX := g++
CXXFLAGS := -std=c++11 -O2 -Wall -Wextra

TARGET := dslc
SRCS := src/main.cpp src/lexer.cpp src/parser.cpp src/ast.cpp src/interp.cpp src/preprocess.cpp
OBJS := $(SRCS:.cpp=.o)

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

test: $(TARGET)
	./run_tests.sh

clean:
	rm -f $(TARGET) $(OBJS) $(TARGET).exe
