#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <sstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
#include <csignal>
#include <chrono>
#include <cctype>
#include <cstring>

// ------------------ globals ------------------
static const char* path[]  = {"/bin", "/usr/bin", nullptr};
static const char* prompt  = "Mshell >> ";
static const char* config  = "shconfig";

std::string HSIZE = "";
std::string VSIZE = "";
std::string RHOST = "";
std::string RPORT = "";

// ------------------ signal handlers ------------------
void zombie_reaper(int) {
    int status = 0;
    while (waitpid(-1, &status, WNOHANG) > 0) {
    }
}

// ------------------ helpers ------------------
static bool isAbsoluteCmd(const char* s) {
    return s && s[0] == '/';
}

static bool hasSlashCmd(const char* s) {
    return s && std::strchr(s, '/') != nullptr;
}

static std::string lowerCmd(const char* s) {
    std::string out = (s ? s : "");
    for (char &c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

static int toIntDefault(const std::string& s, int def) {
    if (s.empty()) return def;
    int x = std::atoi(s.c_str());
    return (x > 0) ? x : def;
}

// ------------------ shconfig ------------------
void intialize() {
    int fd = open(config, O_RDONLY);
    if (fd < 0) {
        perror("open shconfig");
        std::cout << "HSIZE = " << HSIZE
                  << " VSIZE = " << VSIZE
                  << " RHOST = " << RHOST
                  << " RPORT = " << RPORT << "\n";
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

        // trim leading whitespace
        std::size_t i = 0;
        while (i < line.size() && std::isspace((unsigned char)line[i])) i++;
        if (i > 0) line.erase(0, i);

        // skip blank/comment lines
        if (line.empty() || line[0] == '#') {
            start = end + 1;
            continue;
        }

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

// ------------------ "more" (local) ------------------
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
        if (n == 0) return !out.empty();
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

// ------------------ args helpers (local) ------------------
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
    for (std::size_t i = 0; args[i] != nullptr; i++) std::free(args[i]);
    std::free(args);
}

static std::size_t argCount(char** args) {
    if (!args) return 0;
    std::size_t n = 0;
    while (args[n] != nullptr) n++;
    return n;
}

// ------------------ local executor ------------------
void runCommand(char** args, int pos = 0) {
    if (!args || !args[pos]) return;

    if (lowerCmd(args[pos]) == "exit") {
        std::cout << "Bye Byeeeee... :(\n";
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
    if (pid < 0) { perror("fork"); return; }

    if (pid == 0) {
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
    } else {
        int status = 0;
        waitpid(pid, &status, 0);
    }
}

void runcommandHidden(char** args) {
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return; }

    if (pid == 0) {
        runCommand(args, 1);
        std::cout << "Backgound running done\n";
        std::cout.flush();
        _exit(0);
    } else {
        std::cout << "[bg] started pid " << pid << "\n";
        std::cout.flush();
    }
}

// ------------------ remote helpers ------------------
static int connect_tcp(const std::string& host, const std::string& port) {
    struct addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res = nullptr;
    int rc = getaddrinfo(host.c_str(), port.c_str(), &hints, &res);
    if (rc != 0) {
        std::cerr << "getaddrinfo: " << gai_strerror(rc) << "\n";
        return -1;
    }

    int fd = -1;
    for (struct addrinfo* p = res; p; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
            freeaddrinfo(res);
            return fd;
        }
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return -1;
}

static bool send_all(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, 0);
        if (n > 0) { sent += (size_t)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        return false;
    }
    return true;
}

// Remote: one command = one connection
static std::string sendRemoteOnce(const std::string& cmd) {
    int fd = connect_tcp(RHOST, RPORT);
    if (fd < 0) return "connect failed\n";

    std::string msg = cmd + "\n";
    if (!send_all(fd, msg.c_str(), msg.size())) {
        close(fd);
        return "send failed\n";
    }

    std::string out;
    char rbuf[4096];

    while (true) {
        ssize_t n = recv(fd, rbuf, sizeof(rbuf), 0);
        if (n > 0) { out.append(rbuf, (size_t)n); continue; }
        if (n == 0) break;
        if (errno == EINTR) continue;
        out += std::string("recv error: ") + std::strerror(errno) + "\n";
        break;
    }

    close(fd);
    return out;
}

static void runRemoteForeground(const std::string& cmd) {
    std::string reply = sendRemoteOnce(cmd);
    std::cout << reply;
    if (!reply.empty() && reply.back() != '\n') std::cout << "\n";
    std::cout.flush();
}

static void runRemoteBackground(std::string cmd) {
    std::thread([cmd]() {
        std::string reply = sendRemoteOnce(cmd);
        std::cout << reply;
        if (!reply.empty() && reply.back() != '\n') std::cout << "\n";
        std::cout << "[bg remote done]\n";
        std::cout << prompt;
        std::cout.flush();
    }).detach();
}

// ------------------ entry ------------------
int main(int argc, char** argv, char** envp) {
    intialize();
    std::signal(SIGCHLD, zombie_reaper);

    std::cout << "And so it starts... \nMShell Started \n";

    while (true) {
        std::cout << prompt;
        std::cout.flush();

        std::string RawInput;
        if (!std::getline(std::cin, RawInput)) break;

        // trim leading spaces
        std::size_t i = 0;
        while (i < RawInput.size() && std::isspace((unsigned char)RawInput[i])) i++;
        if (i > 0) RawInput.erase(0, i);

        if (RawInput.empty()) continue;

        // LOCAL if starts with '!'
        bool local = false;
        if (!RawInput.empty() && RawInput[0] == '!') {
            local = true;
            RawInput.erase(0, 1);
            if (!RawInput.empty() && RawInput[0] == ' ') RawInput.erase(0, 1);
        }

        // BACKGROUND if starts with '&' (works for local and remote)
        bool bg = false;
        if (RawInput.size() >= 1 && RawInput[0] == '&') {
            bg = true;
            RawInput.erase(0, 1);
            if (!RawInput.empty() && RawInput[0] == ' ') RawInput.erase(0, 1);
        }

        if (RawInput.empty()) continue;

        if (local) {
            // LOCAL path: tokenize and use your existing runCommand logic
            char** args = getArguments(RawInput);
            if (argCount(args) == 0) { freeArguments(args); continue; }

            if (bg) {
                // make args look like: ["&", ...] so your runcommandHidden works
                // easiest: rebuild a string with "& " prefix and re-tokenize
                freeArguments(args);
                args = getArguments(std::string("& ") + RawInput);
                runcommandHidden(args);
            } else {
                runCommand(args, 0);
            }

            freeArguments(args);
        } else {
            // REMOTE path: send to server (one connection per command)
            if (RHOST.empty() || RPORT.empty()) {
                std::cout << "Missing RHOST/RPORT in shconfig\n";
                std::cout.flush();
                continue;
            }

            if (bg) runRemoteBackground(RawInput);
            else    runRemoteForeground(RawInput);
        }
    }

    return 0;
}