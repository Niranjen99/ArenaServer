# ArenaServer

[![CI](https://github.com/Niranjen99/ArenaServer/actions/workflows/ci.yml/badge.svg)](https://github.com/Niranjen99/ArenaServer/actions/workflows/ci.yml)

A real-time multiplayer game server in C++20 for Linux: one server process decides where every player is, and browsers connect to it over WebSockets to play a small top-down arena game.

**Status: work in progress.** The server is currently a WebSocket echo server: the network layer and the WebSocket protocol are done, the game comes next. See the [Roadmap](#roadmap).

**Tech stack:** C++20, Linux (`epoll`, `timerfd`), CMake, GoogleTest, GitHub Actions. The server itself has no third-party dependencies.

## Build and run

Linux only. On Windows, use WSL (Ubuntu).

One-time setup on Ubuntu:

```bash
sudo apt update
sudo apt install -y build-essential cmake gdb valgrind
```

Build, test and run:

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/arena_server            # listens on port 9000 (--port N to change)
```

To try it, open any browser's developer console (F12) and run:

```js
const ws = new WebSocket("ws://localhost:9000");
ws.onmessage = (e) => console.log("echo:", e.data);
ws.onopen = () => ws.send("hello arena");
```

From a Windows Command Prompt, the same through WSL:

```bat
wsl -d Ubuntu --cd /mnt/d/Projects/ArenaServer -- cmake -S . -B build
wsl -d Ubuntu --cd /mnt/d/Projects/ArenaServer -- cmake --build build -j
wsl -d Ubuntu --cd /mnt/d/Projects/ArenaServer -- ctest --test-dir build --output-on-failure
```

To build with AddressSanitizer and UndefinedBehaviorSanitizer (this is what CI does):

```bash
cmake -S . -B build-asan -DARENA_SANITIZE=ON
cmake --build build-asan -j
ctest --test-dir build-asan --output-on-failure
```

## Layout

```
src/
  main.cpp         the server executable
  arena/           everything else, built as a library so tests can link it
    net/           epoll TCP server, sockets, file descriptor ownership
    ws/            WebSocket handshake, frames, per-client protocol state
    util/          SHA-1, base64, UTF-8 validation (written by hand)
tests/             GoogleTest unit tests
.github/workflows/ CI: gcc and clang, sanitizers on
```

## Roadmap

- [x] Project skeleton: CMake build, unit tests, CI
- [x] TCP server on `epoll` with non-blocking sockets
- [x] WebSocket handshake and framing, written by hand
- [ ] Game world with a fixed tick rate
- [ ] Message format and the browser client
- [ ] Walls, coins and a scoreboard
- [ ] Load-testing bots and measurements
- [ ] Handling slow, broken and lagging clients
- [ ] Sending only what changed
- [ ] Valgrind and sanitizer runs under load
