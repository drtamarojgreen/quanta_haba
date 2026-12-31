# Sorrel SDD cards: each cards/*.cpp is a standalone card binary. Cards link a support library
# built from the project's own sources (parser, core, engine, editor core, headless toolkit),
# so nothing outside the C++17 standard library is needed.
#
#   make -C tests/sdd test            build and run every card (exit status = failed cards)
#   make -C tests/sdd test CARD=HababFormatClass
#   SDD_PACKAGING=1 make -C tests/sdd test   also run the packaging audit (needs `make package`)
CXX ?= g++
SRC := ../../src/c
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wno-unused-parameter
# -MMD -MP: objects are rebuilt when a header they include changes (see the -include below).
DEPFLAGS := -MMD -MP
INCLUDES := -I./cpp/util -I$(SRC)/parser -I$(SRC)/core -I$(SRC)/editor -I$(SRC)/export -I$(SRC)/network \
            -I$(SRC)/graphics -I$(SRC)/app -I$(SRC)/ui -I$(SRC)/ui/platform
LDLIBS := -pthread
# scripts/coverage.sh builds instrumented cards in another directory (BIN_DIR=...).
BIN_DIR ?= bin
OBJ_DIR := $(BIN_DIR)/obj

SUPPORT_SRCS := parser/HabaParser.cpp parser/ScriptAnalyzer.cpp core/StringUtils.cpp core/ConfigManager.cpp \
    core/Crypto.cpp network/OAuthClient.cpp editor/EditorLogic.cpp export/html_generator.cpp \
    $(patsubst $(SRC)/%,%,$(filter-out $(SRC)/graphics/habab_tool.cpp,$(wildcard $(SRC)/graphics/*.cpp))) \
    $(patsubst $(SRC)/%,%,$(wildcard $(SRC)/app/*.cpp)) \
    ui/Painter.cpp ui/Toolkit.cpp ui/Widgets.cpp ui/Platform.cpp ui/platform/NullPlatform.cpp ui/platform/PlatformDefault.cpp
SUPPORT_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(SUPPORT_SRCS))
SUPPORT_LIB := $(BIN_DIR)/libsdd_support.a

CARDS := $(wildcard cards/*.cpp)
BINS := $(patsubst cards/%.cpp,$(BIN_DIR)/%,$(CARDS))

all: $(BINS)

$(OBJ_DIR)/%.o: $(SRC)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) $(INCLUDES) -c $< -o $@

$(SUPPORT_LIB): $(SUPPORT_OBJS)
	$(AR) rcs $@ $^

$(BIN_DIR)/%: cards/%.cpp cpp/util/fact_utils.h $(SUPPORT_LIB)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $< $(SUPPORT_LIB) -o $@ $(LDLIBS)

test: all
	@sh ./run_cards.sh $(CARD)

clean:
	rm -rf $(BIN_DIR) checkouts

.PHONY: all test clean

-include $(patsubst %.o,%.d,$(SUPPORT_OBJS))
