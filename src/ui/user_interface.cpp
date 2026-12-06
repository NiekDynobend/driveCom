#include "ui/user_interface.h"
#include "serial/frame_link.h"
#include "serial/protocol.h"

#include <iostream>
#include <sstream>
#include <string>

UserInterface::UserInterface(FrameLink& link) : link_(link) {}

void UserInterface::run()
{
    const char* help = "Commands: connect [COM port], disconnect, ping, current, "
                       "encoder [0|1], enable <speed -100..100>, set_pwm <percent -100..100>, "
                       "disable, help, quit\n";
    std::cout << help;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string command;
        std::string extra;
        if (!(input >> command)) {
            continue;
        }

        if (command == "connect") {
            std::string port;
            if (!(input >> port)) {
                port = "COM7";
            }
            if (input >> extra) {
                std::cout << "Usage: connect [COM port]\n";
            } else if (link_.connect(port)) {
                std::cout << "Connected to " << port << " at 115200 8N1.\n";
            }
            continue;
        }

        int speed = 0;
        uint8_t encoderIndex = 0;
        const bool setPwm = command == "set_pwm";
        const bool enableDrive = command == "enable" || setPwm;
        if (enableDrive) {
            if (!(input >> speed) || speed < -100 || speed > 100 || input >> extra) {
                std::cout << "Usage: " << command << " <integer "
                          << (setPwm ? "percent" : "speed") << " -100..100>\n";
                continue;
            }
        } else if (command == "encoder") {
            std::string index;
            if (input >> index) {
                if ((index != "0" && index != "1") || input >> extra) {
                    std::cout << "Usage: encoder [0|1]   (0 = motor 1, the default; 1 = motor 2)\n";
                    continue;
                }
                encoderIndex = static_cast<uint8_t>(index[0] - '0');
            }
        } else if (input >> extra) {
            std::cout << help;
            continue;
        }

        if (command == "disconnect") {
            std::cout << (link_.disconnect() ? "Disconnected.\n" : "Could not close the serial port.\n");
        } else if (command == "ping") {
            if (link_.ping()) {
                std::cout << "Pong received.\n";
            }
        } else if (command == "current") {
            uint8_t status = 0;
            int milliamps = 0;
            int millivolts = 0;
            if (link_.requestCurrent(status, milliamps, millivolts)) {
                switch (status) {
                case CURRENT_STATUS_OK: std::cout << "Current: " << milliamps << " mA , " <<"Voltage: " << millivolts << " mV \n"; break;
                case CURRENT_STATUS_SENSOR_ERROR: std::cout << "Current sensor unavailable or read failed.\n"; break;
                case CURRENT_STATUS_INVALID_REQUEST: std::cout << "Drive rejected the current request.\n"; break;
                default: std::cout << "Unknown current status: " << static_cast<int>(status) << '\n'; break;
                }
            }
        } else if (command == "encoder") {
            uint8_t status = 0;
            int32_t counts = 0;
            int countsPerSecond = 0;
            if (link_.requestEncoder(encoderIndex, status, counts, countsPerSecond)) {
                switch (status) {
                case ENCODER_STATUS_OK:
                    std::cout << "Encoder " << static_cast<int>(encoderIndex) << ": " << counts
                              << " counts, " << countsPerSecond << " counts/s\n";
                    break;
                case ENCODER_STATUS_UNAVAILABLE: std::cout << "Encoder " << static_cast<int>(encoderIndex)
                                                           << " is not enabled in the firmware.\n"; break;
                case ENCODER_STATUS_INVALID_REQUEST: std::cout << "Drive rejected the encoder request.\n"; break;
                default: std::cout << "Unknown encoder status: " << static_cast<int>(status) << '\n'; break;
                }
            }
        } else if (enableDrive || command == "disable") {
            uint8_t status = 0;
            int appliedSpeed = 0;
            const auto controlword = enableDrive ? CW_ENABLE : CW_DISABLE;
            if (link_.setDrive(controlword, speed, status, appliedSpeed)) {
                switch (status) {
                case COMMAND_STATUS_OK:
                    std::cout << (setPwm ? "Applied PWM: " : "Applied speed: ")
                              << appliedSpeed << "%\n";
                    break;
                case COMMAND_STATUS_INVALID: std::cout << "Drive rejected the command.\n"; break;
                case COMMAND_STATUS_DRIVER_ERROR: std::cout << "Motor driver failed to apply the command.\n"; break;
                default: std::cout << "Unknown command status: " << static_cast<int>(status) << '\n'; break;
                }
            }
        } else if (command == "quit") {
            return;
        } else {
            std::cout << help;
        }
    }
}
