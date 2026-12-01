CXX ?= c++
ROOT_CONFIG ?= root-config
WCSIM_DIR ?= /home/frantisek/Software/WCSim/wcsim-install
CLI11_INCLUDE_DIR ?= /usr/include
TARGET ?= VerifyOutput
ENTRYEXIT_TARGET ?= findEntryExitPoint

CXXFLAGS ?= -O2 -Wall -Wextra -std=c++20
CPPFLAGS += -I$(WCSIM_DIR)/include/WCSim -I$(CLI11_INCLUDE_DIR) $(shell $(ROOT_CONFIG) --cflags)
LDFLAGS += -L$(WCSIM_DIR)/lib -Wl,-rpath,$(WCSIM_DIR)/lib
LDLIBS += -lWCSimRoot $(shell $(ROOT_CONFIG) --libs)

.PHONY: all clean

all: $(TARGET) $(ENTRYEXIT_TARGET)

$(TARGET): VerifyOutput.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) $(LDLIBS) -o $@

# Only needs ROOT and CLI11, not the WCSim libraries.
$(ENTRYEXIT_TARGET): findEntryExitPoint.cc
	$(CXX) -I$(CLI11_INCLUDE_DIR) $(shell $(ROOT_CONFIG) --cflags) $(CXXFLAGS) $< $(shell $(ROOT_CONFIG) --libs) -o $@

clean:
	rm -f $(TARGET) $(ENTRYEXIT_TARGET)
