
CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -g

all: server client

server: server.cpp transport.cpp transport.h consts.h
	$(CXX) $(CXXFLAGS) server.cpp transport.cpp -o server

client: client.cpp transport.cpp transport.h consts.h
	$(CXX) $(CXXFLAGS) client.cpp transport.cpp -o client

clean:
	rm -f server client

.PHONY: all clean
