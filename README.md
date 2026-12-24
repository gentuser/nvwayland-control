# nvwayland-control

Lightweight native **C++20 / Qt6** desktop utility for monitoring and controlling NVIDIA GPUs on **Linux Wayland** (designed for **KDE Plasma 6**), without relying on legacy X11 `nvidia-settings`.

---

## Why this project?

On Wayland, `nvidia-settings` loses most of its control and PowerMizer capabilities because they depend on X11 extensions (`NV-CONTROL`). `nvwayland-control` talks directly to **NVML** (`libnvidia-ml.so`) and Linux `sysfs` to expose telemetry, clock tuning, fan curves, and performance modes inside a native Qt6/KDE interface that respects the system `QPalette`.

---

## Features

### GPU & Telemetry
- Live metrics: GPU temperature, power draw (W), core clock, memory clock, VRAM usage, GPU/Encoder/Decoder utilization.
- Multi-fan telemetry (reads all channels via `nvmlDeviceGetNumFans` / `nvmlDeviceGetFanSpeed_v2` so GPUs where `Fan 0` reports `0%` and `Fan 1` reports active RPM still display accurately).
- Hardware & PCIe details: GPU UUID, CUDA cores, VBIOS version, memory bus width, PCIe bus ID, PCI vendor/device IDs, current/max PCIe generation and link width, link speed (`GT/s`), PCIe TX/RX throughput, IRQ (via `sysfs`), persistence mode.
- **Resizable BAR / AMD SAM** detection (reads `BAR1` size from `/sys/bus/pci/devices/<busId>/resource`).
- Real-time temperature and power history charts (`Qt6 Charts`, optional).

### Power & Cooling
- **Custom Fan Curve Editor** (interactive graphical curve + synchronized sliders/spinboxes).
- Native KDE look & feel (`QPalette`, no hardcoded neon themes).
- Presets (`Quiet`, `Balanced`, `Aggressive`, `Custom`), drag & drop points, double-click to add, right-click to remove.
- Linear interpolation with configurable hysteresis and update interval.
- Multi-fan control (`setFanSpeedPercent` and `resetFanToAuto` apply across all detected fan indices).

### Clock Offsets & Performance Mode (Safe Mode)
- Core & Memory clock offsets (`nvmlDeviceSetGpcClkVfOffset` / `nvmlDeviceSetMemClkVfOffset`) clamped to hardware limits when Safe Mode is enabled.
- **Performance Mode (PowerMizer equivalent on Wayland)** via NVML locked clocks:
  - `Adaptive (Default)`
  - `Power Saving`
  - `Prefer Maximum Performance`

### Display & Color (KDE Plasma 6 / Wayland)
- Display configuration, VRR policy, scaling, and rotation via `kscreen-doctor`.
- Night Light configuration and live reconfigure via `kwriteconfig6` and `org.kde.KWin.NightLight` D-Bus.

### Privilege Handling
- Runs unprivileged for telemetry.
- Uses a persistent elevated helper (`pkexec <binary> --helper`) communicating over `stdin`/`stdout` so you unlock once instead of getting prompted on every button click or fan-curve tick.
- Automatically shuts down cleanly on GUI exit or `EOF`.

---

## Dependencies

### Build Dependencies (Ubuntu / Kubuntu / Debian)
No KDE/KF6 development headers are required to **compile** or launch `nvwayland-control` (it links only against Qt6 and NVML).

```bash
sudo apt update
sudo apt install -y \
  build-essential \
  cmake \
  qt6-base-dev \
  qt6-charts-dev \
  libnvidia-ml-dev
```
- `qt6-base-dev` provides `Core`, `Widgets`, `DBus`, and `Test` (required).
- `qt6-charts-dev` is optional (`QUIET` in CMake) and enables real-time history charts.
- `libnvidia-ml-dev` provides NVML headers; the runtime library is supplied by your NVIDIA driver package (e.g., `libnvidia-compute-620`).

### Arch Linux
```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-charts nvidia-utils
```

### Runtime Dependencies (KDE Plasma 6 / Wayland — Optional)
The **Display** and **Color (Night Light)** pages gracefully degrade if these Plasma runtime tools are missing:
- `kscreen-doctor` (`libkscreen-bin` — Display settings, VRR, scaling, rotation)
- `kwriteconfig6` (`libkf6config-bin` — Night Light configuration writes)
- `org.kde.KWin` / `org.kde.KWin.NightLight` D-Bus service (live Night Light control & reconfigure)
- `pkexec` (`polkitd` / `pkexec` — required for the persistent elevated `--helper` session)

---

## Build & Test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
```

Run the application:
```bash
./build/nvwayland-control
```

---

## Project Structure

- `src/main.cpp` — Application entry point and `--helper` privileged loop.
- `src/core/GpuTypes.hpp` — Shared telemetry, capabilities, fan curve, and `GpuPerfMode` structs/enums.
- `src/core/IGpuBackend.hpp` — Abstract backend interface.
- `src/core/NvmlBackend.hpp/.cpp` — NVML + `sysfs` implementation (telemetry, ReBAR, multi-fan, clock offsets, locked clocks).
- `src/core/KdeDisplayBackend.hpp/.cpp` — KDE Plasma Wayland display backend (`kscreen-doctor`).
- `src/core/KdeColorService.hpp/.cpp` — KDE Night Light service (`kwriteconfig6` + `org.kde.KWin.NightLight`).
- `src/ui/DashboardWidget.*` — Telemetry view and real-time charts.
- `src/ui/FanCurveWidget.*` — Interactive `QPainter` fan curve editor.
- `src/ui/MainWindow.*` — Main navigation, Power & Cooling, Clock Offsets, Performance Mode, and persistent helper management.

---

## Safety & Notes

- Root privileges are required only for write operations (clock offsets, locked clocks, persistence mode, fan control).
- Safe Mode clamps all offset values to hardware limits exposed by NVML.
- On Wayland, `Core`/`Memory` clock offsets shift the voltage/frequency curve under load; in idle states, clock readouts may remain low unless `Prefer Maximum Performance` is active.
- Fan curve testing: always verify physical fan spin and temperatures under load.

## License

GPL-3.0-or-later (see `LICENSE`).

---

## Disclaimer

**Use at your own risk.** `nvwayland-control` is a **personal, independent open-source project** and is **not intended to replace official NVIDIA utilities or drivers**.

- **No affiliation:** This project is **not affiliated with, endorsed by, sponsored by, or supported by NVIDIA Corporation** (or the KDE project). "NVIDIA" and related names/trademarks belong to their respective owners and are used purely for descriptive/compatibility purposes.
- **No warranty:** This software is provided **"AS IS"**, without warranty of any kind, express or implied, as detailed in the GPL-3.0-or-later license.
- **Hardware & stability risk:** Modifying GPU clock offsets, locked clocks, power limits, persistence mode, or custom fan curves can cause system instability, crashes, overheating, reduced component lifespan, data loss, or hardware damage. Always monitor physical fan spin and temperatures, and test changes conservatively.
- **Limitation of liability:** Neither the author nor any contributors—nor NVIDIA—shall be held liable for any damages, malfunctions, or losses arising from the use or misuse of this software.
