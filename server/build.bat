@echo off
rem Build the server on Windows with a MinGW / MSYS2 g++ (no make needed).
cd /d "%~dp0"
g++ -std=c++98 -O2 -Wall -Wextra -o tibiaesp.exe main.cpp login_protocol.cpp game_session.cpp inventory.cpp world_map.cpp frame.cpp netmsg.cpp net.cpp rsa.cpp bignum.cpp xtea.cpp -lws2_32
if errorlevel 1 (
    echo BUILD FAILED
    exit /b 1
)
echo Built tibiaesp.exe
