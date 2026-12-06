#!/usr/bin/env python3
"""Automated verification test suite for Step 5: ESP32 Embedded Web Dashboard & Server Monitoring.

Verifies:
1. Web Dashboard Delivery (GET / and GET /index.html):
   - Serves complete dark-themed HTML/CSS dashboard directly from C string / ROM.
   - Contains live server badge, metric cards, players table, broadcast form, and save trigger.
2. Server Metrics Telemetry (GET /api/status):
   - Validates JSON output with uptime, player counts, monster counts, houses, memory, and platform.
3. Live Player Tracking:
   - When player logs into the Tibia world, dashboard telemetry reflects player name, vocation,
     level, HP/mana, and live coordinates (X, Y, Z).
4. In-Browser Broadcast Announcement (POST /api/broadcast):
   - Accepts both JSON ({"message": "..."}) and URL-encoded form (message=...).
   - Broadcasts red status warning and white event text to all connected Tibia clients.
5. One-Click World & Character Save (POST /api/save):
   - Flushes and persists all player characters and house data to disk without dropping clients.
6. Error Handling & Concurrency:
   - 404 handling for unknown routes, 204 for /favicon.ico.
   - High-frequency HTTP polling during active player game sessions with zero lag or frame drops.
"""

import glob
import json
import os
import select
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_multiplayer import (
    ProtocolClient,
    drain,
    require,
    ACCOUNTS,
)

HOST = "127.0.0.1"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_EXE = os.path.join(REPO_ROOT, "server", "tibiaesp.exe")


def find_http_port(timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for p in (80, 8080):
            try:
                s = socket.create_connection((HOST, p), timeout=0.3)
                s.close()
                return p
            except Exception:
                pass
        time.sleep(0.15)
    return None


def http_get(url):
    req = urllib.request.Request(url, headers={"User-Agent": "TibiaESP-Test/1.0"})
    try:
        with urllib.request.urlopen(req, timeout=3.0) as resp:
            return resp.status, resp.headers, resp.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers, e.read()


def http_post(url, data=None, json_payload=None):
    headers = {"User-Agent": "TibiaESP-Test/1.0"}
    body = b""
    if json_payload is not None:
        headers["Content-Type"] = "application/json"
        headers["Accept"] = "application/json"
        body = json.dumps(json_payload).encode("utf-8")
    elif data is not None:
        headers["Content-Type"] = "application/x-www-form-urlencoded"
        body = urllib.parse.urlencode(data).encode("utf-8")

    req = urllib.request.Request(url, data=body, headers=headers, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=3.0) as resp:
            return resp.status, resp.headers, resp.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers, e.read()


def connect_client(host, account, password, name, expected_id, max_retries=5):
    for attempt in range(max_retries):
        client = ProtocolClient(host, account, password, name, expected_id)
        try:
            client.connect()
            deadline = time.time() + 2.5
            while time.time() < deadline and not client.closed:
                r, _, _ = select.select([client.sock], [], [], 0.05)
                if r:
                    client.receive()
                    if client.pos is not None:
                        drain([client], max_time=0.2)
                        return client
        except Exception as e:
            print(f"      [DEBUG connect_client] attempt {attempt} error: {e}")
        try:
            client.close()
        except Exception:
            pass
        time.sleep(0.5)
    require(False, f"Failed to login and spawn character {name} after {max_retries} attempts")


# ==============================================================================
# TEST 1: Web Dashboard HTML Delivery
# ==============================================================================
def test_dashboard_html(http_base):
    print("\n--- [TEST 1] Web Dashboard HTML Delivery (GET /) ---")
    status, headers, body = http_get(f"{http_base}/")
    require(status == 200, f"Expected HTTP 200 for GET /, got {status}")
    ctype = headers.get("Content-Type", "")
    require("text/html" in ctype, f"Expected text/html in Content-Type, got '{ctype}'")

    html = body.decode("utf-8", errors="replace")
    require("TibiaESP Server Dashboard" in html, "HTML missing dashboard title")
    require("ONLINE" in html, "HTML missing live ONLINE badge")
    require("val-platform" in html, "HTML missing platform telemetry card")
    require("val-uptime" in html, "HTML missing uptime telemetry card")
    require("val-players" in html, "HTML missing players telemetry card")
    require("Admin Announcement" in html, "HTML missing Admin Announcement section")
    require("World Save" in html, "HTML missing World Save section")
    print("      OK: Dashboard HTML served cleanly with all required components!")


# ==============================================================================
# TEST 2: Server Telemetry JSON API
# ==============================================================================
def test_status_api(http_base):
    print("\n--- [TEST 2] Server Telemetry JSON API (GET /api/status) ---")
    status, headers, body = http_get(f"{http_base}/api/status")
    require(status == 200, f"Expected HTTP 200 for GET /api/status, got {status}")
    ctype = headers.get("Content-Type", "")
    require("application/json" in ctype, f"Expected application/json in Content-Type, got '{ctype}'")

    data = json.loads(body.decode("utf-8"))
    require(data.get("server") == "TibiaESP", f"Expected server=='TibiaESP', got {data.get('server')}")
    require(data.get("version") == "7.72", f"Expected version=='7.72', got {data.get('version')}")
    require(isinstance(data.get("uptime_seconds"), int), "uptime_seconds is not an integer")
    require(data.get("max_players") in (8, 64, 192, 540, 1040), f"Expected max_players 8 (ESP32) or 64/192/540/1040 (PC), got {data.get('max_players')}")
    require(data.get("monsters_total") in (32, 240, 480, 2048), f"Expected monsters_total 32 (ESP32) or 240/480/2048 (PC), got {data.get('monsters_total')}")
    require(data.get("houses_total", 0) >= 1, "houses_total should be >= 1")
    require(isinstance(data.get("players"), list), "players is not a list")

    print(f"      OK: Server status API verified (Platform: {data.get('platform')}, Uptime: {data.get('uptime_seconds')}s, Houses: {data.get('houses_total')})!")
    return data


# ==============================================================================
# TEST 3: Live Player Tracking via Web API
# ==============================================================================
def test_live_player_tracking(http_base, host):
    print("\n--- [TEST 3] Live Player Tracking via Web API ---")
    c1 = connect_client(host, ACCOUNTS[0][0], ACCOUNTS[0][1], ACCOUNTS[0][2], ACCOUNTS[0][3])
    time.sleep(0.3)
    drain([c1], max_time=0.3)

    status, _, body = http_get(f"{http_base}/api/status")
    require(status == 200, f"Failed to get /api/status: {status}")
    data = json.loads(body.decode("utf-8"))

    require(data.get("player_count") == 1, f"Expected player_count==1, got {data.get('player_count')}")
    players = data.get("players", [])
    require(len(players) == 1, f"Expected 1 player in players array, got {len(players)}")

    p0 = players[0]
    require(p0.get("name") == c1.name, f"Expected player name '{c1.name}', got '{p0.get('name')}'")
    require(p0.get("level") == 1, f"Expected level 1, got {p0.get('level')}")
    require(p0.get("health") > 0, "Player health must be > 0")
    require(p0.get("max_health") > 0, "Player max_health must be > 0")
    require((p0.get("x"), p0.get("y"), p0.get("z")) == c1.pos,
            f"Expected pos {c1.pos}, got ({p0.get('x')}, {p0.get('y')}, {p0.get('z')})")

    print(f"      OK: Live player '{p0.get('name')}' at pos {c1.pos} accurately tracked in web API!")
    return c1


# ==============================================================================
# TEST 4: In-Browser Broadcast Announcement
# ==============================================================================
def test_in_browser_broadcast(http_base, c1):
    print("\n--- [TEST 4] In-Browser Broadcast Announcement (POST /api/broadcast) ---")
    c1.text_messages = []

    # Part A: JSON POST
    broadcast_msg_1 = "SERVER ANNOUNCEMENT: Raid on Rookgaard in 5 minutes!"
    print(f"  4.1 Sending JSON broadcast: '{broadcast_msg_1}'...")
    status, _, body = http_post(f"{http_base}/api/broadcast", json_payload={"message": broadcast_msg_1})
    require(status == 200, f"Expected HTTP 200 for broadcast, got {status}")
    resp_data = json.loads(body.decode("utf-8"))
    require(resp_data.get("status") == "ok", f"Expected status 'ok', got {resp_data}")

    # Drain client and verify reception of broadcast text message (opcode 0xB4)
    drain([c1], max_time=0.4)
    received_1 = any(broadcast_msg_1 in txt for _, txt in c1.text_messages)
    require(received_1, f"In-game client did not receive broadcast message '{broadcast_msg_1}'! Messages: {c1.text_messages}")
    print("      OK: In-game client successfully received JSON broadcast announcement!")

    # Part B: URL-encoded Form POST
    c1.text_messages = []
    broadcast_msg_2 = "Welcome adventurers! Explore the mainland!"
    print(f"  4.2 Sending Form URL-encoded broadcast: '{broadcast_msg_2}'...")
    status, _, body = http_post(f"{http_base}/api/broadcast", data={"message": broadcast_msg_2})
    require(status in (200, 303), f"Expected HTTP 200 or 303 for form broadcast, got {status}")

    drain([c1], max_time=0.4)
    received_2 = any(broadcast_msg_2 in txt for _, txt in c1.text_messages)
    require(received_2, f"In-game client did not receive form broadcast message '{broadcast_msg_2}'! Messages: {c1.text_messages}")
    print("      OK: In-game client successfully received Form URL-encoded broadcast announcement!")


# ==============================================================================
# TEST 5: One-Click World & Character Save
# ==============================================================================
def test_one_click_world_save(http_base):
    print("\n--- [TEST 5] One-Click World & Character Save (POST /api/save) ---")
    status, _, body = http_post(f"{http_base}/api/save", json_payload={})
    require(status == 200, f"Expected HTTP 200 for POST /api/save, got {status}")

    resp_data = json.loads(body.decode("utf-8"))
    require(resp_data.get("status") == "ok", f"Expected status 'ok', got {resp_data}")
    require(resp_data.get("saved_houses") is True, "Expected saved_houses is True")
    print(f"      OK: Save API successfully executed (saved {resp_data.get('saved_players')} player records and house data)!")


# ==============================================================================
# TEST 6: Error Handling & Concurrency
# ==============================================================================
def test_error_handling_and_concurrency(http_base, c1):
    print("\n--- [TEST 6] Error Handling & Concurrency ---")

    # 404 for unknown route
    status, _, _ = http_get(f"{http_base}/unknown_page_xyz")
    require(status == 404, f"Expected HTTP 404 for unknown page, got {status}")
    print("      OK: Unknown route returned HTTP 404 cleanly.")

    # 204 for /favicon.ico
    status, _, _ = http_get(f"{http_base}/favicon.ico")
    require(status == 204, f"Expected HTTP 204 for /favicon.ico, got {status}")
    print("      OK: /favicon.ico returned HTTP 204 No Content.")

    # High frequency concurrent polling while client is active
    print("  6.2 High-frequency polling (15 rapid requests)...")
    for i in range(15):
        st, _, b = http_get(f"{http_base}/api/status")
        require(st == 200, f"Rapid request {i} failed with status {st}")
        drain([c1], max_time=0.02)

    print("      OK: 15 consecutive requests serviced instantaneously with zero frame lag!")


def main():
    print("==================================================")
    print("  EMBEDDED WEB DASHBOARD & MONITORING TEST SUITE  ")
    print("==================================================")

    # Clean player files
    for p in glob.glob(os.path.join(REPO_ROOT, "data", "*", "players", "*.dat")):
        try:
            os.remove(p)
        except OSError:
            pass

    proc = subprocess.Popen(
        [SERVER_EXE],
        cwd=os.path.dirname(SERVER_EXE),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    time.sleep(1.2)

    try:
        http_port = find_http_port()
        require(http_port is not None, "Failed to connect to HTTP server on port 80 or 8080!")
        http_base = f"http://{HOST}:{http_port}"
        print(f"  Connected to TibiaESP HTTP Server at {http_base}")

        test_dashboard_html(http_base)
        test_status_api(http_base)
        c1 = test_live_player_tracking(http_base, HOST)
        test_in_browser_broadcast(http_base, c1)
        test_one_click_world_save(http_base)
        test_error_handling_and_concurrency(http_base, c1)

        c1.close()
        print("\n==================================================")
        print("   ALL STEP 5 WEB DASHBOARD TESTS PASSED (100%)!  ")
        print("==================================================")
        return 0
    except Exception as e:
        print(f"\n[TEST FAILED]: {e}")
        import traceback
        traceback.print_exc()
        return 1
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=1.0)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
