# CPU-Hex – Magisk Module

**Secure CPU affinity and priority optimizer for Android devices.**

CPU-Hex intelligently adjusts CPU affinity, scheduling priority, and real-time policies for critical Android system processes using direct syscalls—eliminating shell injection vulnerabilities present in traditional optimizers.

Created by **MK43**

---

## Features

### Security First
* **No shell commands** – Uses direct Linux syscalls (`sched_setaffinity`, `setpriority`, `sched_setscheduler`)
* **Input validation** – Strict PID/TID validation prevents injection attacks
* **Safe file operations** – Direct file I/O instead of shell pipes

### Performance Optimization
* **Auto CPU topology detection** – Dynamically detects core count and generates optimal affinity masks
* **High-priority tuning** for essential Android services (`system_server`, `zygote`, `surfaceflinger`, etc.)
* **Real-time scheduling** for graphics and touch input threads (SCHED_FIFO)
* **Background process throttling** to free up resources for active tasks
* **Smart launcher detection** – Automatically finds and optimizes RenderThread for common launchers
* **IRQ affinity tuning** for touch and display interrupts

### Robust Error Handling
* Proper exception handling with detailed error logging
* Graceful degradation when features aren't available
* Comprehensive logging for debugging

---

## Installation

1. Download the latest release ZIP from Releases
2. Open **Magisk Manager** (or KernelSU/APatch)
3. Tap **Modules** → **Install from storage**
4. Select the downloaded ZIP and install
5. Reboot your device

The module will automatically start optimizing after boot completion.

---

## How It Works

### Architecture Detection
CPU-Hex scans `/sys/devices/system/cpu/` to detect available CPU cores and automatically generates optimal affinity masks:
- **Performance cores**: Upper portion of CPU range (typically cores 4-7 on octa-core)
- **Efficiency cores**: Lower portion of CPU range (typically cores 0-3 on octa-core)

### Process Classification
Processes are matched against curated patterns and categorized as:
- **High Priority**: System-critical services (nice -10, perf cores)
- **Real-Time**: Graphics/touch threads (SCHED_FIFO priority 50, perf cores)
- **Low Priority**: Background tasks (nice +5, efficient cores)

### Secure Implementation
Unlike traditional optimizers that use `popen()` and shell commands:
```cpp
// OLD (vulnerable): executeCmd("taskset -p " + mask + " " + tid);
// NEW (secure): syscall(__NR_sched_setaffinity, tid, sizeof(cpu_set_t), &cpuSet);
```

### Logging
All actions logged to:
- `/data/adb/modules/cpu_hex/logs/main.log` – Normal operations
- `/data/adb/modules/cpu_hex/logs/error.log` – Errors and warnings

---

## Requirements

* Root access via **Magisk**, **KernelSU**, or **APatch**
* Android 8.0+ (API 26+) recommended
* No BusyBox required (uses native C++ syscalls)

---

## Supported Devices

* ARM64-v8a (most modern Android devices)
* ARMv7 (armeabi-v7a)
* x86 / x86_64 (emulators and some tablets)

---

## Comparison: CPU-Hex vs Traditional Optimizers

| Feature | CPU-Hex | Others |
|---------|---------|--------|
| Shell command injection risk | ❌ None | ⚠️ High |
| CPU topology auto-detection | ✅ Yes | ❌ Hardcoded |
| Input validation | ✅ Strict | ⚠️ Minimal |
| Error handling | ✅ Comprehensive | ⚠️ Basic |
| Logging | ✅ Detailed | ⚠️ Limited |
| Portable masks | ✅ Dynamic | ❌ Static |

---

> [!CAUTION]
> This module modifies kernel scheduler behavior. While designed to be safe:
> - Always backup your data before installing
> - Test on non-critical devices first
> - Author is not responsible for any software or hardware damage
> - Use at your own risk

---

> [!NOTE]
> - All changes are **temporary** – reset after reboot
> - Safe to uninstall from Magisk at any time
> - May have reduced effect on heavily customized vendor kernels that override scheduler settings
> - RT scheduling requires kernel support (most Android kernels have this enabled)

---

## Changelog

### v3.0.0 (CPU-Hex Rebrand)
- Complete rewrite with security-first approach
- Eliminated all shell command usage (no more `popen()`)
- Added direct syscall wrappers for `sched_setaffinity`, `setpriority`, `sched_setscheduler`
- Implemented automatic CPU topology detection
- Added strict PID/TID validation to prevent injection
- Improved error handling and logging
- Smart launcher detection without shell commands
- IRQ affinity optimization using safe file I/O

### v2.1.3 (Previous)
- Basic task optimization
- Hardcoded CPU masks
- Shell-based command execution

---

## License

**This project is licensed under the** [MIT License](LICENSE)

Copyright (c) MK43

---

## Credits

* Created by **MK43**
* Based on concepts from MMT Extended framework
* Security improvements inspired by modern C++ best practices