#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>

#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <iostream>
#include <string>
#include <cctype>
#include <netdb.h>

// ------------------ globals ------------------
static const char* config  = "shconfig";

std::string HSIZE = "";
std::string VSIZE = "";
std::string RHOST = "";
std::string RPORT = "";

// ------------------ shconfig ------------------
void intialize() {
    int fd = open(config, O_RDONLY);
    if (fd < 0) {
        perror("open shconfig");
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

        std::size_t i = 0;
        while (i < line.size() && std::isspace((unsigned char)line[i])) i++;
        if (i > 0) line.erase(0, i);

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
}

// ------------------ socket helpers ------------------
static int connect_tcp(const std::string& host, const std::string& port) {
    struct addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_UNSPEC;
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

// ------------------ ONE COMMAND = ONE CONNECTION ------------------
static std::string sendCommandOnce(const std::string& command) {
    int fd = connect_tcp(RHOST, RPORT);
    if (fd < 0) return "connect failed\n";

    std::string msg = command + "\n";
    if (!send_all(fd, msg.c_str(), msg.size())) {
        close(fd);
        return "send failed\n";
    }

    // read ALL response until server closes (best for one-connection-per-command)
    std::string out;
    char rbuf[4096];

    while (true) {
        ssize_t n = recv(fd, rbuf, sizeof(rbuf), 0);
        if (n > 0) {
            out.append(rbuf, (size_t)n);
            continue;
        }
        if (n == 0) break;            // server closed => done
        if (errno == EINTR) continue;
        out += std::string("recv error: ") + std::strerror(errno) + "\n";
        break;
    }

    close(fd);
    return out;
}

int main() {
    intialize();

    if (RHOST.empty() || RPORT.empty()) {
        std::cerr << "Missing RHOST/RPORT in shconfig\n";
        return 1;
    }

    std::cout << "Using " << RHOST << ":" << RPORT << "\n";
    std::cout << "Type lines to send. Each line = new connection. Ctrl+D to quit.\n";

    std::string line;
    while (std::getline(std::cin, line)) {
        std::string reply = sendCommandOnce(line);
        std::cout << reply;
        if (!reply.empty() && reply.back() != '\n') std::cout << "\n";
        std::cout.flush();
    }

    return 0;
}