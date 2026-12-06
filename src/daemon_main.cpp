#include "drive/drive_controller.h"
#include "drive/serial_drive.h"
#include "drive/sim_drive.h"
#include "net/tcp_server.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {

std::atomic<bool> g_stop{false};

void onSignal(int)
{
    g_stop = true;
}

void usage()
{
    std::cout << "Usage: drive_daemon [--sim | --serial <port>] [--port 5000] [--watchdog-ms 500]\n"
                 "  --sim          use the simulated drive (default)\n"
                 "  --serial <p>   use the STM32 on this serial port, e.g. COM7 or /dev/ttyUSB0\n"
                 "  --port <n>     TCP port for the UI (default 5000)\n"
                 "  --watchdog-ms  disable the drive when no setpoint arrives for this long (default 500)\n";
}

}  // namespace

int main(int argc, char** argv)
{
    std::string serialPort;
    int port = 5000;
    int watchdogMs = 500;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << name << " needs a value.\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--sim") {
            serialPort.clear();
        } else if (arg == "--serial") {
            serialPort = next("--serial");
        } else if (arg == "--port") {
            port = std::atoi(next("--port"));
        } else if (arg == "--watchdog-ms") {
            watchdogMs = std::atoi(next("--watchdog-ms"));
        } else if (arg == "--help" || arg == "-h") {
            usage();
            return 0;
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            usage();
            return 2;
        }
    }
    if (port < 0 || port > 65535 || watchdogMs < 50) {
        std::cerr << "Port must be 0..65535 and the watchdog at least 50 ms.\n";
        return 2;
    }

    std::unique_ptr<IDrive> drive;
    if (serialPort.empty()) {
        drive = std::make_unique<SimDrive>();
    } else {
        drive = std::make_unique<SerialDrive>(serialPort);
    }

    DriveController controller(std::move(drive), std::chrono::milliseconds(watchdogMs));
    std::string error;
    if (!controller.start(error)) {
        std::cerr << "Could not start the drive: " << error << "\n";
        return 1;
    }
    TcpServer server(controller, port);
    if (!server.start(error)) {
        std::cerr << error << "\n";
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::cout << "drive_daemon: drive=" << controller.driveKind() << " port=" << server.port()
              << " watchdog=" << watchdogMs << " ms. Press Ctrl+C to stop.\n";

    while (!g_stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::cout << "Stopping.\n";
    server.stop();
    controller.stop();
    return 0;
}
