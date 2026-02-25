#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstddef> 
#include <cstdlib>
#include <sstream>
#include <stdio.h>
#include <iostream>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <cerrno>
#include <csignal>
#include <chrono>
#include <cctype>
#include <cstring>

static const char* path[]  = {"/bin", "/usr/bin", nullptr};
static const char* prompt  = "Mshell >> ";
static const char* config  = "shconfig";
std::string HSIZE = "";
std::string VSIZE = "";
std::string RHOST = "";
std::string RPORT = "";

static bool isAbsoluteCmd(const char* s) {
    return s && s[0] == '/';
}

static bool hasSlashCmd(const char* s) {
    return s && std::strchr(s, '/') != nullptr;
}

static int toIntDefault(const std::string& s, int def) {
    if (s.empty()) return def;
    int x = std::atoi(s.c_str());
    return (x > 0) ? x : def;
}

static bool readLineFD(int fd, std::string& out) {
    out.clear();
    char c;

    while (true) {
        ssize_t n = read(fd, &c, 1);

        if (n > 0) {
            if (c == '\n') return true;
            out.push_back(c);
            continue;
        }

        if (n == 0) {
            return !out.empty();
        }

        if (errno == EINTR) continue;
        perror("more read");
        return false;
    }
}

static bool waitForEnterOnly() {
    char c = 0;

    while (true) {
        ssize_t n = read(STDIN_FILENO, &c, 1);
        if (n > 0) break;
        if (n == 0) return false;
        if (errno == EINTR) continue;
        perror("more stdin read");
        return false;
    }

    if (c == '\n') return true;

    while (c != '\n') {
        ssize_t n = read(STDIN_FILENO, &c, 1);
        if (n <= 0) break;
    }
    return false;
}

static std::string lowerCmd(const char* s) {
    std::string out = (s ? s : "");
    for (char &c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

void intialize() {
    int fd = open(config, O_RDONLY);
    if (fd < 0) {
        perror("open shconfig");
        std::cout << "HSIZE = " << HSIZE << " VSIZE = " << VSIZE << "\n";
        std::cout.flush();
        return;
    }

    std::string file;
    char buf[1024];

    while (true) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n > 0) file.append(buf, (size_t)n);
        else if (n == 0) break;
        else {
            if (errno == EINTR) continue;
            perror("read shconfig");
            close(fd);
            return;
        }
    }
    close(fd);

    std::size_t start = 0;
    while (start < file.size()) {
        std::size_t end = file.find('\n', start);
        if (end == std::string::npos) end = file.size();

        std::string line = file.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        std::string key, val;
        std::stringstream ssin(line);
        ssin >> key >> val;

        if (key == "HSIZE" && !val.empty()) HSIZE = val;
        if (key == "VSIZE" && !val.empty()) VSIZE = val;
        if (key == "RHOST" && !val.empty()) RHOST = val;
        if (key == "RPORT" && !val.empty()) RPORT = val;

        start = end + 1;
    }

    std::cout << "HSIZE = " << HSIZE
              << " VSIZE = " << VSIZE
              << " RHOST = " << RHOST
              << " RPORT = " << RPORT << "\n";
    std::cout.flush();
}

void runMore(const std::string& filename) {
    int vsize = toIntDefault(VSIZE, 40);
    int hsize = toIntDefault(HSIZE, 75);

    int fd = open(filename.c_str(), O_RDONLY);
    if (fd < 0) {
        std::string msg = "more: " + filename;
        perror(msg.c_str());
        return;
    }

    std::string hdr = "--- more: " + filename + " ---\n";
    (void)write(STDOUT_FILENO, hdr.c_str(), hdr.size());

    std::string line;

    while (true) {
        for (int i = 0; i < vsize; i++) {
            bool ok = readLineFD(fd, line);
            if (!ok) { close(fd); return; }

            if ((int)line.size() > hsize) line.resize((size_t)hsize);

            if (!line.empty()) (void)write(STDOUT_FILENO, line.data(), line.size());
            (void)write(STDOUT_FILENO, "\n", 1);
        }

        (void)write(STDOUT_FILENO, ":", 1);

        if (!waitForEnterOnly()) {
            close(fd);
            return;
        }
    }
}

char** getArguments(const std::string& input) {
    std::vector<std::string> tokens;
    std::istringstream iss(input);
    std::string tok;

    while (iss >> tok) tokens.push_back(tok);

    char** args = (char**)std::calloc(tokens.size() + 1, sizeof(char*));
    if (!args) return nullptr;

    for (std::size_t i = 0; i < tokens.size(); i++) {
        args[i] = (char*)std::malloc(tokens[i].size() + 1);
        if (!args[i]) {
            for (std::size_t j = 0; j < i; j++) std::free(args[j]);
            std::free(args);
            return nullptr;
        }
        std::memcpy(args[i], tokens[i].c_str(), tokens[i].size() + 1);
    }

    args[tokens.size()] = nullptr;
    return args;
}

void freeArguments(char** args) {
    if (!args) return;
    for (std::size_t i = 0; args[i] != nullptr; i++) {
        std::free(args[i]);
    }
    std::free(args);
}

static std::size_t argCount(char** args) {
    if (!args) return 0;
    std::size_t n = 0;
    while (args[n] != nullptr) n++;
    return n;
}

void runCommand(char** args, int pos = 0){
    if (!args || !args[pos]) return;

    if (lowerCmd(args[pos]) == "exit") {
        std::cout << "Bye Byeeeee... :(\n";
        std::cout.flush();
        std::exit(EXIT_SUCCESS);
    }

    if (lowerCmd(args[pos]) == "more") {
        if (!args[pos + 1]) {
            std::cout << "more: too few arguments\n";
            std::cout.flush();
            return;
        }
        runMore(args[pos + 1]);
        return;
    }

    if (lowerCmd(args[pos]) == "wait") {
        if (!args[pos + 1]) {
            std::cout << "usage: wait <seconds>\n";
            std::cout.flush();
            return;
        }
        int time = std::stoi(args[pos + 1]);
        std::this_thread::sleep_for(std::chrono::seconds(time));
        std::cout << "program has waited : " << time << "\n";
        std::cout.flush();
        return;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        return;
    }
    else if (pid == 0) {

        if (isAbsoluteCmd(args[pos])) {
            execv(args[pos], args + pos);
            perror("execv");
            _exit(127);
        }

        if (hasSlashCmd(args[pos])) {
            std::cout << "Ignored (not absolute path): " << args[pos] << "\n";
            std::cout.flush();
            _exit(127);
        }

        for (int i = 0; path[i]; i++) {
            std::string full = std::string(path[i]) + "/" + args[pos];
            execv(full.c_str(), args + pos);
        }

        perror("execv");
        std::cout << "unknown command: " << args[pos] << "\n";
        std::cout.flush();
        _exit(127);
    }
    else {
        int status = 0;
        waitpid(pid, &status, 0);
        return;
    }
}

int main(int argc, char** argv) {

    intialize();

    int port = 0;
    if (argc >= 2) port = std::atoi(argv[1]);
    else if (!RPORT.empty()) port = std::atoi(RPORT.c_str());
    else port = 8080;

    int serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    if (serverSocket < 0) { perror("socket"); return 1; }

    int yes = 1;
    if (setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0) {
        perror("setsockopt");
        close(serverSocket);
        return 1;
    }

    sockaddr_in serverAddress;
    std::memset(&serverAddress, 0, sizeof(serverAddress));
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons((uint16_t)port);
    serverAddress.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(serverSocket, (struct sockaddr*)&serverAddress, sizeof(serverAddress)) < 0) {
        perror("bind");
        close(serverSocket);
        return 1;
    }

    if (listen(serverSocket, 5) < 0) {
        perror("listen");
        close(serverSocket);
        return 1;
    }

    std::cout << "Server listening on port " << port << "\n";
    std::cout.flush();

    while (true) {

        int clientSocket = accept(serverSocket, nullptr, nullptr);
        if (clientSocket < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            continue;
        }

        // Fork per client so we can safely redirect stdio and run commands
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            close(clientSocket);
            continue;
        }

        if (pid == 0) {
            // child: redirect client socket to stdin/stdout/stderr
            dup2(clientSocket, STDIN_FILENO);
            dup2(clientSocket, STDOUT_FILENO);
            dup2(clientSocket, STDERR_FILENO);

            close(clientSocket);
            close(serverSocket);

            // read one command (one recv)
            char buffer[2048] = {0};
            ssize_t got = recv(STDIN_FILENO, buffer, sizeof(buffer) - 1, 0);
            if (got <= 0) _exit(0);

            buffer[got] = '\0';
            std::string RawInput(buffer);
            while (!RawInput.empty() && (RawInput.back() == '\n' || RawInput.back() == '\r'))
                RawInput.pop_back();

            char** args = getArguments(RawInput);

            if (argCount(args) == 0) {
                freeArguments(args);
                _exit(0);
            }

            // IMPORTANT: treat & as FOREGROUND on server (so output returns)
            if (std::strcmp(args[0], "&") == 0) {
                runCommand(args, 1);
            } else {
                runCommand(args, 0);
            }

            freeArguments(args);
            _exit(0);
        }

        // parent: close client socket and keep accepting
        close(clientSocket);
        // optionally reap children later; not required for this quick server
    }

    close(serverSocket);
    return 0;
}