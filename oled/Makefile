CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
TARGET ?= cloudkey-oled

.PHONY: all check clean
all: $(TARGET)

$(TARGET): main.cpp fonts.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) main.cpp -pthread $(LDFLAGS) -o $@

check: $(TARGET)
	$(abspath $(TARGET)) --self-test

clean:
	rm -f $(TARGET)
