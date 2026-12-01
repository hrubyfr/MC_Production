CXX ?= c++
ROOT_CONFIG ?= root-config
WCSIM_DIR ?= /home/frantisek/Software/WCSim/wcsim-install
CLI11_INCLUDE_DIR ?= /usr/include
TARGET ?= VerifyOutput

CXXFLAGS ?= -O2 -Wall -Wextra -std=c++17
CPPFLAGS += -I$(WCSIM_DIR)/include/WCSim -I$(CLI11_INCLUDE_DIR) $(shell $(ROOT_CONFIG) --cflags)
LDFLAGS += -L$(WCSIM_DIR)/lib -Wl,-rpath,$(WCSIM_DIR)/lib
LDLIBS += -lWCSimRoot $(shell $(ROOT_CONFIG) --libs)

.PHONY: all clean

all: $(TARGET)

$(TARGET): VerifyOutput.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) $(LDLIBS) -o $@

clean:
	rm -f $(TARGET)
