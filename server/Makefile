# Builds the server with any reasonably old g++ (C++98 is enough).
#   make          build
#   make test     build and run the RSA/XTEA/frame self test
#   make clean

CXX      ?= g++
CXXFLAGS ?= -std=c++98 -O2 -Wall -Wextra -pedantic

SRCS = main.cpp accounts.cpp spells.cpp fluids.cpp combat_model.cpp monster_catalog.cpp npc_catalog.cpp login_protocol.cpp game_session.cpp inventory.cpp world_map.cpp frame.cpp netmsg.cpp net.cpp rsa.cpp bignum.cpp xtea.cpp
HDRS = config.h accounts.h spells.h fluids.h combat_model.h monster_catalog.h npc_catalog.h login_protocol.h game_session.h inventory.h world_map.h frame.h netmsg.h net.h rsa.h rsa_keys.h bignum.h xtea.h

ifeq ($(OS),Windows_NT)
TARGET = tibiaesp.exe
LDLIBS = -lws2_32
else
TARGET = tibiaesp
LDLIBS =
endif

all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CXX) $(CXXFLAGS) -o $@ $(SRCS) $(LDLIBS)

test: $(TARGET)
	./$(TARGET) --selftest

clean:
	rm -f tibiaesp tibiaesp.exe

.PHONY: all test clean
