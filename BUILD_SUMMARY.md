# nvwayland-control — Build Summary

Native Wayland alternative to `nvidia-settings` for KDE Plasma 6.
C++20 / Qt 6 / CMake / CTest / Qt Linguist. Target: NVIDIA RTX 3090,
driver 620 (`nvml.h` API version 12).

## Build verification

```
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
```

Result: **build succeeds, 100% tests passed (2/2, `gpu_logic` + `revert_confirm_dialog`)**.

Detected during configure:

```
-- Qt6 Charts found
-- NVML library found: /usr/lib/x86_64-linux-gnu/libnvidia-ml.so
```

## What was built

- `src/core/CoreInfo.hpp/.cpp` — `CoreInfo` with `kVersion = "0.1.0"`,
  `kAppName = "nvwayland-control"`.
- `src/core/GpuTypes.hpp` — `ClockOffsetRange`, `GpuTelemetry`,
  `PowerRange`, `GpuCapabilities`, `GpuResult`.
- `src/core/IGpuBackend.hpp` — backend interface. All setters clamp to the
  ranges reported by `capabilities()`; unsupported capabilities are
  rejected.
- `src/core/NvmlBackend.hpp/.cpp` — real NVML backend (`HAS_NVML=1` when
  `libnvidia-ml.so` is found; otherwise all calls fail cleanly with
  `"NVML not available"` and the header member is compiled out).
  - Telemetry: GPU name, `NVML_TEMPERATURE_GPU`, power (mW → W),
    graphics/memory clocks (`NVML_CLOCK_ID_CURRENT`), memory usage
    (bytes → MiB), fan 0 speed.
  - Power limit: `nvmlDeviceGetPowerManagementLimitConstraints` /
    `nvmlDeviceGetPowerManagementLimit` and
    `nvmlDeviceSetPowerManagementLimit_v2` with `nvmlPowerValue_v2_t`
    (`version = nvmlPowerValue_v2`, `powerScope = NVML_POWER_SCOPE_GPU`).
  - Fans: `nvmlDeviceGetNumFans`, `nvmlDeviceGetFanSpeed_v2`,
    `nvmlDeviceSetFanControlPolicy`, `nvmlDeviceSetFanSpeed_v2`.
  - Clock offsets: `*MinMaxVfOffset` / `*VfOffset` for capability ranges;
    `nvmlDeviceSetGpcClkVfOffset` / `nvmlDeviceSetMemClkVfOffset`.
  - `NVML_ERROR_NO_PERMISSION` is reported as "root or Polkit privileges
    required".
- `src/core/KdeDisplayBackend.hpp/.cpp` — `kscreen-doctor -j` JSON parsing
  (connected/enabled, current mode size/refresh, scale, rotation,
  position, HDR, SDR brightness, WCG, ICC profile, `vrrPolicy`) and
  application via `kscreen-doctor` argument builders. One bad argument
  aborts the whole atomic invocation, so `runKScreenDoctor` treats
  `Unable to parse arguments` on stdout/stderr as a failure even though
  the process exits 0. 5 s timeout, non-zero-exit / invalid-JSON handling.
  Argument builders (`vrrPolicyArg`, `modeArg`, `scaleArg`, `rotationArg`,
  `positionArg`, `hdrArg`, `sdrBrightnessArg`, `wcgArg`, `iccProfileArg`)
  are unit-tested without executing `kscreen-doctor`.
- `src/core/KdeColorService.hpp/.cpp` — KWin Night Light over the session
  D-Bus (`org.kde.KWin` at `/org/kde/KWin/NightLight`, verified by
  `gdbus introspect`): `preview` / `stopPreview` / temperature and
  availability reads. All calls fail gracefully when KWin is absent.
  `unsupportedFeaturesExplanation()` documents that Digital Vibrance and
  XNVCtrl per-pixel RGB curves have no Wayland equivalent.
- `src/ui/DashboardWidget.hpp/.cpp` — telemetry labels and progress bars;
  under `HAS_QT_CHARTS`, three scrolling history charts (temperature,
  power, clock; last 120 samples). `setPowerLimitWatts()` enables power-bar
  scaling.
- `src/ui/MainWindow.hpp/.cpp` — five sidebar pages:
  - *GPU & Telemetry* — `DashboardWidget`, refreshed every 1000 ms.
  - *Power & Cooling* — power-limit spin box and per-fan controls,
    all ranges from `capabilities()`. Fan rows are rebuilt on every
    `refreshCapabilities()` via `clearLayoutContents()` (recursive,
    preserving the unsupported label — see bug fixes below).
  - *Clock Offsets (Safe Mode)* — spins/buttons disabled until Safe Mode
    is enabled and the corresponding capability is supported; resets
    both offsets to 0.
  - *Display (KDE Wayland)* — connected outputs only; resolution,
    refresh rate, scale, rotation, position, HDR, SDR brightness, WCG,
    VRR policy and ICC profile applied through `KdeDisplayBackend`, with
    an auto-revert confirmation dialog.
  - *Color* — Night Light temperature preview through `KdeColorService`.
- `src/ui/RevertConfirmDialog.hpp/.cpp` — countdown dialog that reverts
  (or applies) when accepted/rejected/expired; `confirmWithAutoRevert()`
  wires the revert lambda for display settings.
- `src/main.cpp` — loads `QTranslator` from the embedded `:/i18n`
  resource.
- `i18n/nvwayland_it.ts` — 135 strings; 117 translated to Italian,
  18 unfinished. `lrelease` compiles it to `build/i18n/nvwayland_it.qm`,
  embedded via `qt_add_resources` (prefix `/i18n`).
- `tests/test_gpu_logic.cpp` — 19 tests: mock-backend clamping /
  rejection / telemetry pass-through / reset behaviour, `NvmlBackend`
  construction smoke test, and `KdeDisplayBackend` JSON parsing /
  argument-builder tests (including the `vrrpolicy` spelling).
- `tests/test_revert_confirm_dialog.cpp` — 5 tests: default 10 s
  countdown, keep/revert decisions, expiry, countdown decrement.

## Bug fixes (verified against the installed `kscreen-doctor`)

- **Fan cleanup use-after-free (`src/ui/MainWindow.cpp`).**
  `refreshCapabilities()` previously rebuilt the fan layout with
  `takeAt(0)` / `deleteLater()` on every item, including the persistent
  `m_fanUnsupportedLabel`, then touched the label again via
  `setVisible()`. The second refresh (e.g. via Safe Mode toggling)
  therefore dereferenced a deleted widget. Nested `QHBoxLayout` rows also
  leaked their child widgets. Fixed by `clearLayoutContents()` (recursive;
  `preserved` widget detached but kept alive, all other widgets
  `deleteLater()`'d, nested layouts deleted immediately), called with
  `m_fanUnsupportedLabel` preserved.
- **`kscreen-doctor` VRR argument rejected (`src/core/KdeDisplayBackend.cpp`).**
  The CLI spelling is lowercase `vrrpolicy`, not the JSON key's camelCase
  `vrrPolicy`. The bad argument aborted the whole atomic invocation
  (including Revert via `applySnapshot`), and `runKScreenDoctor` only
  checked the exit code — which stays 0 on parse failures — so the
  failure looked like success. `vrrPolicyArg()` now emits
  `output.<name>.vrrpolicy.<never|always|automatic>` and
  `runKScreenDoctor()` checks combined stdout/stderr for
  `Unable to parse arguments`.

## Fallbacks and missing dependencies

- **Qt6 LinguistTools CMake config is absent** (no
  `Qt6LinguistTools*Config.cmake`; `qt6-tools-dev` not installed, only
  `qt6-tools-dev-tools` 6.10.2). Fallback in `CMakeLists.txt`:
  `find_package(Qt6 COMPONENTS ... LinguistTools QUIET)`; when absent,
  a custom command runs `lrelease` (found via `HINTS /usr/lib/qt6/bin`)
  and the resulting QM is embedded with `qt_add_resources`. This fallback
  was exercised and verified. To use the first-class CMake path:
  `sudo apt install qt6-tools-dev` (and re-run CMake).
- `Qt6::Charts` is optional (`find_package(... QUIET)`); when absent the
  dashboard falls back to progress bars only (`HAS_QT_CHARTS=0`).
- NVML is optional; when `libnvidia-ml.so` is absent, `NvmlBackend`
  reports unavailability cleanly (`HAS_NVML=0`).
- `/usr/bin/lupdate` is a Qt5 shim on this system; use
  `/usr/lib/qt6/bin/lupdate` (and `lrelease`) for translation work.

## Environment notes (verified)

- CMake 4.2.3; Qt 6.10.2.
- `sudo -n` is not available (`sudo: interactive authentication is
  required`); privilege-dependent NVML writes therefore fail with the
  "root or Polkit privileges required" message.
- `kscreen-doctor -j` on this machine returns a live `DP-1` output
  (string mode ids, integer `vrrPolicy`/`rotation`, `sdr-brightness`,
  `wcg`, `pos`). The `vrrpolicy` CLI spelling and `never`/`always`/
  `automatic` values were verified by live probes: the camelCase form
  fails with `Unable to parse arguments` and exit code 0; the lowercase
  form applies and re-queries as `vrrPolicy` 0/1/2.
- NVML header 620 has no `NVML_FAN_POLICY_TEMPERATURE_CONTROLS`; the
  auto-policy constant is guarded with `#ifdef`, falling back to
  `NVML_FAN_POLICY_TEMPERATURE_CONTINOUS_SW` (header typo) = `0`.

## Known limitations / TODO

- No Polkit helper yet: privileged NVML writes (power limit, fan, clock
  offsets) require root. A privileged helper is the next step.
- `NvmlBackend` uses GPU index 0 only; multi-GPU selection is not yet
  implemented.
- `MainWindow` owns a heap-allocated `KdeDisplayBackend` (deleted in
  the destructor); `NvmlBackend` is held via `std::unique_ptr<IGpuBackend>`.
- 18 Italian translations in `i18n/nvwayland_it.ts` are still unfinished.
