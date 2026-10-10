@echo off
rem Build the login server on Windows with a MinGW / MSYS2 g++ (no make needed).
cd /d "%~dp0"
g++ -std=c++98 -O2 -Wall -Wextra -o loginserver.exe main.cpp login_protocol.cpp netmsg.cpp net.cpp rsa.cpp bignum.cpp xtea.cpp -lws2_32
if errorlevel 1 (
    echo BUILD FAILED
    exit /b 1
)
echo Built loginserver.exe
