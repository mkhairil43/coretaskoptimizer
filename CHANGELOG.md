# CPU-Hex Changelog

## v3.0.0 - Complete Security Rewrite (CPU-Hex Rebrand)

**Created by MK43**

### 🛡️ Security Improvements
- **Eliminated all shell command injection vulnerabilities**
  - Removed `popen()` usage entirely
  - Replaced shell-based `taskset`, `renice`, `chrt` commands with direct syscalls
  - Implemented `sched_setaffinity()`, `setpriority()`, `sched_setscheduler()` wrappers
  
- **Input validation hardening**
  - Strict PID/TID range validation (0 < pid < 4194304)
  - Numeric validation for all process/thread identifiers
  - Safe string handling without buffer overflows

- **Safe file operations**
  - Direct file I/O instead of shell pipes
  - Proper error handling for all file operations
  - No more command concatenation vulnerabilities

### ⚡ Performance Enhancements
- **Auto CPU topology detection**
  - Scans `/sys/devices/system/cpu/` at runtime
  - Dynamically generates optimal affinity masks based on core count
  - Supports any CPU configuration (4-core to 12+ core devices)

- **Optimized compilation**
  - LTO (Link Time Optimization) enabled
  - Function/data section elimination for smaller binary
  - `-O3` optimization level

### 🔧 Feature Improvements
- **Smart launcher detection**
  - No longer relies on `pm` shell commands
  - Scans `/proc/[pid]/cmdline` directly
  - Supports common launchers: Pixel Launcher, AOSP Launcher, OnePlus Launcher, MIUI Home

- **Enhanced IRQ optimization**
  - Safe file-based IRQ affinity setting
  - Support for touch, display, and DSI interrupts
  - Proper CPU list format for `smp_affinity_list`

- **Comprehensive logging**
  - Detailed operation logs with timestamps
  - Separate error logging
  - Success/failure counts for optimizations

### 📁 Path Updates
- Module ID: `cpu_hex` (was `task_optimizer`)
- Log directory: `/data/adb/modules/cpu_hex/logs/`
- Binary name: `cpu_hex` (was `task_optimizer`)

### 🐛 Bug Fixes
- Fixed hardcoded CPU mask assumptions (no longer assumes 8-core)
- Fixed incomplete pattern matching in process detection
- Fixed race conditions in thread enumeration
- Added proper exception handling throughout

### 📝 Code Quality
- Removed empty catch blocks
- Added detailed error messages
- Consistent naming conventions
- Comprehensive inline documentation

---

## v2.1.3 - Previous Version (Task Optimizer)

**Author: c0d3h01**

### Features
- Basic task optimization using shell commands
- Hardcoded CPU masks (f0 for perf, 0f for efficient)
- Process priority adjustment via `renice`
- Real-time scheduling via `chrt`
- Basic logging functionality

### Known Issues (Fixed in v3.0.0)
- ⚠️ Shell command injection vulnerabilities via `popen()`
- ⚠️ No input validation on PIDs/TIDs
- ⚠️ Hardcoded CPU masks don't work on all devices
- ⚠️ Empty exception handlers hide errors
- ⚠️ Relies on external tools (taskset, renice, chrt)

---

## Upgrade Recommendations

If you're upgrading from v2.x to v3.0.0:
1. Uninstall the old module first
2. Reboot your device
3. Install CPU-Hex v3.0.0
4. Reboot again

This ensures clean migration of paths and configurations.
