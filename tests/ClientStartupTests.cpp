// Runs the real client on a pseudo-terminal and types bad input at its
// start-up prompts.
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <poll.h>
#include <string>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>

using namespace std::chrono_literals;

namespace {

int master = -1;
pid_t child = -1;
std::string output;

[[noreturn]] void fail(const std::string& why) {
    std::cerr << why << "\n--- client output ---\n" << output << '\n';
    if (child > 0) kill(child, SIGKILL);
    std::exit(1);
}

// Waits for text the client has not printed before the previous call.
void expect(const std::string& text) {
    static std::size_t seen = 0;
    const auto deadline = std::chrono::steady_clock::now() + 10s;

    while (output.find(text, seen) == std::string::npos) {
        if (std::chrono::steady_clock::now() > deadline) {
            fail("Client never printed: " + text);
        }
        pollfd descriptor{master, POLLIN, 0};
        if (poll(&descriptor, 1, 100) <= 0) continue;
        char buffer[512];
        const ssize_t count = read(master, buffer, sizeof(buffer));
        if (count <= 0) fail("Client exited before printing: " + text);
        output.append(buffer, static_cast<std::size_t>(count));
    }

    seen = output.find(text, seen) + text.size();
}

void type(const std::string& line) {
    if (write(master, line.data(), line.size()) !=
        static_cast<ssize_t>(line.size())) {
        fail("Cannot type into the client");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 2) return 2;

    // A typed address always uses the default port, so the last step needs a
    // server on 4000. The client also saves a token, so give it its own HOME.
    boost::asio::io_context io;
    std::unique_ptr<bingo::server::TcpServer> server;
    try {
        server = std::make_unique<bingo::server::TcpServer>(io, 4000);
    }
    catch (const std::exception&) {
        std::cout << "Port 4000 is busy; not testing a later connection\n";
    }
    char home[] = "/tmp/bingo-startup-XXXXXX";
    if (mkdtemp(home) == nullptr) fail("Cannot create a temporary HOME");
    setenv("HOME", home, 1);

    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master == -1 || grantpt(master) != 0 || unlockpt(master) != 0) {
        fail("Cannot open a pseudo-terminal");
    }
    const std::string slaveName = ptsname(master);

    child = fork();
    if (child == 0) {
        setsid();
        const int slave = open(slaveName.c_str(), O_RDWR);
        dup2(slave, STDIN_FILENO);
        dup2(slave, STDOUT_FILENO);
        dup2(slave, STDERR_FILENO);
        close(master);
        execl(argv[1], argv[1], static_cast<char*>(nullptr));
        _exit(127);
    }

    expect("Enter your player name: ");
    type("\n");
    expect("Player name cannot be empty");
    expect("Enter your player name: ");
    type("abcdefghijklmnopqrstu\n");
    expect("Player name cannot exceed 20 characters");
    expect("Enter your player name: ");
    type("tester\n");

    // ".invalid" never resolves (RFC 2606).
    expect("press Enter to search the network");
    type("nowhere.invalid\n");
    expect("Could not connect");
    expect("press Enter to search the network");

    // The corrected address must be the connection the menus go on to use.
    if (server) {
        std::thread worker([&server] { server->run(); });
        type("127.0.0.1\n");
        expect("Enter your choice: ");
        type("1\n");
        expect("Room ID: ");
        server->stop();
        worker.join();
    }

    std::filesystem::remove_all(home);
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    return 0;
}
