# Headless Mode & Web Architecture in BUTT Enhanced

BUTT Enhanced is transitioning from a standalone GUI application to a powerful **Headless Service**. This architecture decouples the high-performance audio engine from the user interface, allowing for remote monitoring, management, and automation.

## 🚀 Headless Mode Overview

Running BUTT in headless mode disables the native FLTK window while keeping all audio processes, StereoTool processing, and API servers fully active.

### Usage
To start BUTT in headless mode:
```bash
./src/butt -H
```
Or with its long-form alias (if configured):
```bash
./src/butt --headless
```

### Key Benefits
-   **Low Resource Usage**: Eliminates the overhead of graphical rendering.
-   **Remote Management**: Control BUTT from any device on the network via the Web UI.
-   **Server-Ready**: Perfect for running on headless servers, Docker containers, or in the background of a workstation.
-   **Stability**: The audio engine runs independently of the UI state.

### Event Loop Architecture
BUTT historically relied on the FLTK event loop (`Fl::wait()`) even for internal application logic. The new headless mode decouples this:

1.  **Custom Event Loop**: A dedicated loop (`headless_event_loop.cpp`) replaces `Fl::wait()` when `-H` is used.
2.  **Thread Safety**: It implements a thread-safe command queue, allowing the Web API thread to safely inject tasks (like "start streaming") into the main audio thread.
3.  **Timer Abstraction**: A new layer (`timer_abstraction.h`) wraps both `Fl::add_timeout` and our headless timer implementation. Core components like VU-meters and signal detectors use this abstraction, making them agnostic of the GUI state.
4.  **No FLTK initialization**: When in headless mode, no windows are created, and FLTK's internal state is not touched unless necessary for minimal compatibility.

### Benefits
- **Stability**: No risk of crashes due to background thread GUI access.
- **Resource Usage**: Lower CPU and memory footprint (no X11/Cocoa/Main loop overhead).
- **Service-Ready**: Ideal for background execution under Systemd or Docker.

---

## 🏗️ Technical Architecture

The new architecture relies on three main components:

1.  **C++ Audio Engine**: Multi-threaded engine handling input, StereoTool DSP, and output (Streaming/Recording/AES67).
2.  **Mongoose Web Server**: An embedded HTTP/WebSocket server running in its own thread within BUTT.
3.  **Modern Web UI**: A React frontend that communicates with the C++ backend via a JSON API.

### Thread-Safe Control
Commands from the Web UI are injected into the main engine thread using `Fl::awake`. This ensures that starting/stopping streams occurs safely without corrupting the audio state.

---

## 📡 API Reference

### REST API (HTTP)
-   `GET /api/status`: Returns current engine state, metrics (StereoTool), and metadata.
-   `POST /api/control`: Used to send commands.
    -   Payload: `command=start_streaming`, `command=stop_streaming`, `command=emergency_stop`, etc.

### Real-time API (WebSockets)
-   **Endpoint**: `ws://localhost:8080/ws`
-   **Frequency**: 20Hz (every 50ms).
-   **Data**: Instantaneous VU levels, peak levels, and connection status.

---

## 🛠️ Verification & Troubleshooting

### Check Status via CLI
You can verify a headless instance using `curl`:
```bash
curl http://localhost:8080/api/status
```

### Logs
In headless mode, BUTT redirects internal "Info" messages directly to `stdout`:
```text
BUTT: connected
BUTT: Recording started at 2026-01-06 20:10:00
```
