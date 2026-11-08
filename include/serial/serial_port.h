#include <windows.h>
#include <iostream>

#ifndef SERIAL_PORT_H
#define SERIAL_PORT_H

class SerialPort{
    public:
        DCB dcb;      // serial config
        HANDLE hCom; //ticket
        TCHAR * pcCommPort = TEXT("COM7");
        SerialPort(){}


        void init();
        bool connect();
        bool disconnect();
        bool write(uint8_t*, uint8_t);
};

#endif