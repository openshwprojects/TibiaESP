@echo off
rem Build the server on Windows with a MinGW / MSYS2 g++ (no make needed).
cd /d "%~dp0"
if exist "W:\TOOLS\msys64\ucrt64\bin" set PATH=W:\TOOLS\msys64\ucrt64\bin;%PATH%
g++ -std=c++98 -O2 -Wall -Wextra -pedantic -o tibiaesp.exe main.cpp miniz.c sha256.cpp perf.cpp save_queue.cpp accounts.cpp player_store.cpp houses.cpp http_server.cpp spells.cpp fluids.cpp combat_model.cpp monster_catalog.cpp npc_catalog.cpp login_protocol.cpp game_session.cpp inventory.cpp world_map.cpp frame.cpp netmsg.cpp net.cpp rsa.cpp bignum.cpp xtea.cpp -lws2_32
if errorlevel 1 (
    echo BUILD FAILED
    exit /b 1
)
echo Built tibiaesp.exe
