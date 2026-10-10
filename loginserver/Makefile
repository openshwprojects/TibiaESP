# Builds the login server with any reasonably old g++ (C++98 is enough).
#   make          build
#   make test     build and run the RSA/XTEA self test
#   make clean

CXX      ?= g++
CXXFLAGS ?= -std=c++98 -O2 -Wall -Wextra

SRCS = main.cpp login_protocol.cpp netmsg.cpp net.cpp rsa.cpp bignum.cpp xtea.cpp
HDRS = config.h login_protocol.h netmsg.h net.h rsa.h rsa_keys.h bignum.h xtea.h

ifeq ($(OS),Windows_NT)
TARGET = loginserver.exe
LDLIBS = -lws2_32
else
TARGET = loginserver
LDLIBS =
endif

all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CXX) $(CXXFLAGS) -o $@ $(SRCS) $(LDLIBS)

test: $(TARGET)
	./$(TARGET) --selftest

clean:
	rm -f loginserver loginserver.exe

.PHONY: all test clean
