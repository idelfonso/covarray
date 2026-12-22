# Builds the example against an installed covarray through pkg-config:
#
#   PKG_CONFIG_PATH=/some/prefix/lib/pkgconfig make -C examples/pkg_config
CXX ?= c++
CXXFLAGS ?= -std=c++23 -O2

covarray_example: ../main.cpp
	$(CXX) $(CXXFLAGS) $$(pkg-config --cflags covarray) -o $@ $< $$(pkg-config --libs covarray)

.PHONY: clean
clean:
	rm -f covarray_example
