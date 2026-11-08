#include <iostream>
#include "serial/serial_port.h"

void SerialPort::init()
{
    std::cout<<"Init serial port." <<std::endl;
    dcb.DCBlength = sizeof(DCB);
    dcb.BaudRate = 115200;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fBinary = TRUE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
}

bool SerialPort::connect()
{
        std::cout<<"Connect serial port" << std::endl;
        hCom = CreateFile( pcCommPort,
                GENERIC_READ | GENERIC_WRITE,
                0,      //  must be opened with exclusive-access
                NULL,   //  default security attributes
                OPEN_EXISTING, //  must use OPEN_EXISTING
                0,      //  not overlapped I/O
                NULL ); //  hTemplate must be NULL for comm devices
        
        if(hCom==INVALID_HANDLE_VALUE)
        {
            std::cout<<"Create File Failed with Error: " << GetLastError() << std::endl;
            return false;
        }

        //  Initialize the DCB structure.
        SecureZeroMemory(&dcb, sizeof(DCB));

        //  Build on the current configuration by first retrieving all current
        //  settings.
        dcb.DCBlength = sizeof(DCB);
        if(!GetCommState(hCom, &dcb)){
            std::cout << "GetCommState failed: " << GetLastError() << std::endl;
            return false;
        }
        dcb.BaudRate     = CBR_115200;
        dcb.ByteSize     = 8;
        dcb.Parity       = NOPARITY;
        dcb.StopBits     = ONESTOPBIT;
        dcb.fBinary      = TRUE;
        dcb.fOutxCtsFlow = FALSE;
        dcb.fOutxDsrFlow = FALSE;
        dcb.fOutX        = FALSE;
        dcb.fInX         = FALSE;
        dcb.fDtrControl  = DTR_CONTROL_ENABLE;
        dcb.fRtsControl  = RTS_CONTROL_ENABLE;

        if(!SetCommState(hCom, &dcb)){
            std::cout << "SetCommState failed: " << GetLastError() << std::endl;
            return false;
        }
        std::cout << "Connected at 115200 8N1" << std::endl;
        return true;
}

bool SerialPort::disconnect(){
    std::cout<<"disconnecting" << std::endl;
    if(hCom==INVALID_HANDLE_VALUE){
        return true;
    }
    
    BOOL ok = CloseHandle(hCom);
    hCom = INVALID_HANDLE_VALUE;          // mark as closed, so write()/connect() know
    if(!ok){
        std::cout << "CloseHandle failed with error: " << GetLastError() << std::endl;
    }else{
        std::cout<<"disconnecting succesfull" << std::endl;
    }
    
    return ok;
}


bool SerialPort::write(uint8_t*        data, uint8_t len){
    if(hCom == INVALID_HANDLE_VALUE || data==NULL){
        return false;
    }

    DWORD written = 0;                                  // Windows fills this in
    BOOL ok = WriteFile(hCom,                           // which port
                        data,                           // the bytes
                        static_cast<DWORD>(len),        // how many
                        &written,                       // out: how many were actually written
                        nullptr);                       // no async I/O

    return ok && written == len;  
}