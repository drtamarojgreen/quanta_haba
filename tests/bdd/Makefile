# Standalone build of the BDD suite with just a C++17 compiler (CMake builds it too: target
# bdd_tests, CTest name BddTests). No external libraries: the runner (bdd.h) uses the standard
# library only and the steps link the project's own sources.
#
#   make -C tests/bdd test                     run every feature
#   make -C tests/bdd test ARGS="--tags @ui"   pass runner options (see bdd_tests --help)
CXX ?= g++
SRC := ../../src/c
ROOT := $(abspath ../..)
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wno-unused-parameter
# -MMD -MP: objects are rebuilt when a header they include changes (see the -include below).
DEPFLAGS := -MMD -MP
INCLUDES := -I. -I$(SRC)/parser -I$(SRC)/core -I$(SRC)/editor -I$(SRC)/export -I$(SRC)/network \
            -I$(SRC)/graphics -I$(SRC)/app -I$(SRC)/ui -I$(SRC)/ui/platform
DEFINES := -DHABA_SOURCE_ROOT=\"$(ROOT)\" -DHABA_BDD_FEATURES=\"$(ROOT)/tests/bdd/features\"
BIN_DIR := bin
OBJ_DIR := $(BIN_DIR)/obj

SUPPORT_SRCS := parser/HabaParser.cpp parser/ScriptAnalyzer.cpp core/StringUtils.cpp core/ConfigManager.cpp \
    core/Crypto.cpp network/OAuthClient.cpp export/html_generator.cpp \
    $(patsubst $(SRC)/%,%,$(filter-out $(SRC)/graphics/habab_tool.cpp,$(wildcard $(SRC)/graphics/*.cpp))) \
    $(patsubst $(SRC)/%,%,$(wildcard $(SRC)/app/*.cpp)) \
    ui/Painter.cpp ui/Toolkit.cpp ui/Widgets.cpp ui/Platform.cpp ui/platform/NullPlatform.cpp ui/platform/PlatformDefault.cpp
SUPPORT_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/src/%.o,$(SUPPORT_SRCS))
STEP_OBJS := $(patsubst steps/%.cpp,$(OBJ_DIR)/steps/%.o,$(wildcard steps/*.cpp)) $(OBJ_DIR)/bdd_main.o

all: $(BIN_DIR)/bdd_tests

$(OBJ_DIR)/src/%.o: $(SRC)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) $(INCLUDES) -c $< -o $@

$(OBJ_DIR)/steps/%.o: steps/%.cpp bdd.h steps/common.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) $(INCLUDES) $(DEFINES) -c $< -o $@

$(OBJ_DIR)/bdd_main.o: bdd_main.cpp bdd.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) $(INCLUDES) $(DEFINES) -c $< -o $@

$(BIN_DIR)/bdd_tests: $(STEP_OBJS) $(SUPPORT_OBJS)
	$(CXX) $(CXXFLAGS) $^ -o $@ -pthread

test: all
	./$(BIN_DIR)/bdd_tests $(ARGS)

clean:
	rm -rf $(BIN_DIR)

.PHONY: all test clean

-include $(patsubst %.o,%.d,$(SUPPORT_OBJS) $(STEP_OBJS))
