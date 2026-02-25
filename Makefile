CXX      := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -O2 -pthread

CLIENT_SRC := Client.cpp
SERVER_SRC := Server.cpp

CLIENT_BIN := rsshell
SERVER_BIN := server

.PHONY: all clean

all: $(CLIENT_BIN) $(SERVER_BIN)

$(CLIENT_BIN): $(CLIENT_SRC)
	$(CXX) $(CXXFLAGS) $< -o $@

$(SERVER_BIN): $(SERVER_SRC)
	$(CXX) $(CXXFLAGS) $< -o $@

clean:
	rm -f $(CLIENT_BIN) $(SERVER_BIN)