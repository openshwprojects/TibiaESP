import ctypes
from ctypes import wintypes
import os
import sys

kernel32 = ctypes.windll.kernel32

class STARTUPINFOW(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("lpReserved", wintypes.LPWSTR),
        ("lpDesktop", wintypes.LPWSTR),
        ("lpTitle", wintypes.LPWSTR),
        ("dwX", wintypes.DWORD),
        ("dwY", wintypes.DWORD),
        ("dwXSize", wintypes.DWORD),
        ("dwYSize", wintypes.DWORD),
        ("dwXCountChars", wintypes.DWORD),
        ("dwYCountChars", wintypes.DWORD),
        ("dwFillAttribute", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("wShowWindow", wintypes.WORD),
        ("cbReserved2", wintypes.WORD),
        ("lpReserved2", ctypes.c_void_p),
        ("hStdInput", wintypes.HANDLE),
        ("hStdOutput", wintypes.HANDLE),
        ("hStdError", wintypes.HANDLE),
    ]

class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [
        ("hProcess", wintypes.HANDLE),
        ("hThread", wintypes.HANDLE),
        ("dwProcessId", wintypes.DWORD),
        ("dwThreadId", wintypes.DWORD),
    ]

exe_path = os.path.abspath(r"W:\GIT\TibiaESP\Tibia 7.7\Tibia.exe")
work_dir = os.path.dirname(exe_path)
cmdline = f'"{exe_path}"'

si = STARTUPINFOW()
si.cb = ctypes.sizeof(si)
si.lpDesktop = r"WinSta0\Default"

pi = PROCESS_INFORMATION()

print(f"Launching Tibia on user desktop WinSta0\\Default: {cmdline}...")
res = kernel32.CreateProcessW(
    None,
    cmdline,
    None,
    None,
    False,
    0,
    None,
    work_dir,
    ctypes.byref(si),
    ctypes.byref(pi),
)

if not res:
    err = kernel32.GetLastError()
    print(f"CreateProcess failed: {err}")
    sys.exit(1)

print(f"Tibia started with PID {pi.dwProcessId} on WinSta0\\Default. Waiting for exit...")
sys.stdout.flush()

kernel32.CloseHandle(pi.hThread)
# Wait until the user closes Tibia
kernel32.WaitForSingleObject(pi.hProcess, 0xFFFFFFFF)
exit_code = wintypes.DWORD()
kernel32.GetExitCodeProcess(pi.hProcess, ctypes.byref(exit_code))
kernel32.CloseHandle(pi.hProcess)
print(f"Tibia PID {pi.dwProcessId} closed by user with exit code {exit_code.value}.")
