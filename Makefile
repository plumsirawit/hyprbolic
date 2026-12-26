# Else exist specifically for clang
ifeq ($(CXX),g++)
    EXTRA_FLAGS = --no-gnu-unique
else
    EXTRA_FLAGS =
endif

CXXFLAGS ?= -O2
CXXFLAGS += -fPIC -std=c++2b -Wno-narrowing
CXXFLAGS += $(EXTRA_FLAGS) $(shell pkg-config --cflags pixman-1 libdrm hyprland pangocairo libinput libudev wayland-server xkbcommon lua)

SRC = main.cpp overview.cpp BolicGesture.cpp OverviewPassElement.cpp DiskRenderer.cpp
OBJ = $(SRC:%.cpp=build/%.o)

all: hyprbolic.so

hyprbolic.so: $(OBJ)
	$(CXX) -shared $(LDFLAGS) $^ -o $@

build/%.o: %.cpp $(wildcard *.hpp) Makefile
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

test:
	@mkdir -p build
	$(CXX) -std=c++2b tests/geometry.cpp -o build/geometry
	./build/geometry

clean:
	rm -rf ./build/*.o ./build/geometry ./hyprbolic.so

.PHONY: all test clean
