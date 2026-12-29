#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;

constexpr size_t kMaxHeader = 8192;
constexpr int kMaxClients = 64;
std::atomic<int> activeClients{0};

std::string mimeType(const fs::path& p) {
    const std::string e = p.extension().string();
    if (e == ".html") return "text/html; charset=utf-8";
    if (e == ".css")  return "text/css";
    if (e == ".js")   return "text/javascript";
    if (e == ".json") return "application/json";
    if (e == ".txt")  return "text/plain; charset=utf-8";
    if (e == ".png")  return "image/png";
    if (e == ".jpg" || e == ".jpeg") return "image/jpeg";
    return "application/octet-stream";
}

bool sendAll(int fd, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = send(fd, data.data() + sent, data.size() - sent, 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

void respond(int fd, const std::string& status, const std::string& type,
             const std::string& body, bool headOnly = false) {
    std::ostringstream out;
    out << "HTTP/1.1 " << status << "\r\n"
        << "Content-Type: " << type << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n";
    if (!headOnly) out << body;
    sendAll(fd, out.str());
}

void fail(int fd, const std::string& status) {
    respond(fd, status, "text/plain", status + "\n");
}

void handleClient(int fd, const fs::path& root) {

    std::string request;
    char buf[1024];
    while (request.find("\r\n\r\n") == std::string::npos) {
        if (request.size() > kMaxHeader) return fail(fd, "431 Request Header Fields Too Large");
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) return;
        request.append(buf, static_cast<size_t>(n));
    }

    std::istringstream line(request.substr(0, request.find("\r\n")));
    std::string method, target, version;
    if (!(line >> method >> target >> version) || version.rfind("HTTP/1.", 0) != 0 || target[0] != '/')
        return fail(fd, "400 Bad Request");
    std::cout << method << ' ' << target << std::endl;

    if (method != "GET" && method != "HEAD") return fail(fd, "405 Method Not Allowed");

    target = target.substr(0, target.find('?'));
    if (target.back() == '/') target += "index.html";

    std::error_code ec;
    const fs::path file = fs::weakly_canonical(root / target.substr(1), ec);
    if (ec) return fail(fd, "404 Not Found");
    const fs::path rel = file.lexically_relative(root);
    if (rel.empty() || *rel.begin() == "..") return fail(fd, "403 Forbidden");
    if (!fs::is_regular_file(file, ec)) return fail(fd, "404 Not Found");

    std::ifstream in(file, std::ios::binary);
    if (!in) return fail(fd, "404 Not Found");
    const std::string body{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    respond(fd, "200 OK", mimeType(file), body, method == "HEAD");
}

int main(int argc, char* argv[]) {
    int port = 8080;
    fs::path root;
    try {
        if (argc > 1) port = std::stoi(argv[1]);
        root = fs::canonical(argc > 2 ? argv[2] : "public");
    } catch (const std::exception& e) {
        std::cerr << "Usage: " << argv[0] << " [port] [root_dir]\n" << e.what() << '\n';
        return 1;
    }
    if (port < 1 || port > 65535) { std::cerr << "Invalid port\n"; return 1; }

    std::signal(SIGPIPE, SIG_IGN);

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) { perror("bind"); return 1; }
    if (listen(server, SOMAXCONN) < 0) { perror("listen"); return 1; }

    std::cout << "Serving " << root << " on http://localhost:" << port << std::endl;

    while (true) {
        int client = accept(server, nullptr, nullptr);
        if (client < 0) {
            if (errno != EINTR) {
                perror("accept");
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            continue;
        }
        if (activeClients >= kMaxClients) {
            fail(client, "503 Service Unavailable");
            close(client);
            continue;
        }
        timeval timeout{5, 0};
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

        ++activeClients;
        std::thread([client, root] {
            try { handleClient(client, root); }
            catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
            close(client);
            --activeClients;
        }).detach();
    }
}
