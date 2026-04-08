# CPU-Hex Improvement Plan

**Created by MK43**  
**Date:** 2024  
**Module Version:** 3.0.0

---

## Executive Summary

This document outlines potential improvements for the CPU-Hex Magisk Module after comprehensive codebase analysis. The module is already well-architected with security-first design, but several enhancements can improve reliability, performance, and user experience.

---

## 🔴 Critical Priority (Security & Stability)

### 1. Scheduler Policy Error Handling
**File:** `src/main.cpp`  
**Issue:** `sched_setscheduler()` calls don't check return values or log failures  
**Location:** Lines 338, 467  
**Impact:** Silent failures when RT scheduling isn't permitted  

**Fix:**
```cpp
if (sched_setscheduler(tid, SCHED_FIFO, &param) != 0) {
    Logger::logError("sched_setscheduler for " + std::string(pattern), errno);
}
```

**Rationale:** RT scheduling requires CAP_SYS_NICE capability. Failures should be logged for debugging.

---

### 2. Regex Pattern Caching
**File:** `src/main.cpp`  
**Issue:** `std::regex` compiled repeatedly in `getProcessIDs()` for each pattern  
**Location:** Line 119  
**Impact:** Performance degradation during optimization cycle  

**Fix:** Use static regex cache with `std::unordered_map`:
```cpp
static std::unordered_map<std::string, std::regex> regexCache;
static std::mutex regexMutex;

std::lock_guard<std::mutex> lock(regexMutex);
auto it = regexCache.find(patternStr);
if (it == regexCache.end()) {
    it = regexCache.emplace(patternStr, std::regex(patternStr, std::regex_constants::optimize)).first;
}
const auto& regexPattern = it->second;
```

**Rationale:** Regex compilation is expensive. Caching reduces CPU overhead during repeated scans.

---

### 3. File Descriptor Limits
**File:** `src/main.cpp`  
**Issue:** No handling for EMFILE (too many open files) when scanning `/proc`  
**Location:** Multiple file operations  
**Impact:** Potential failures on devices with low FD limits  

**Fix:** Add FD limit check at startup:
```cpp
struct rlimit rl;
if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur < 256) {
    rl.rlim_cur = 256;
    setrlimit(RLIMIT_NOFILE, &rl);
}
```

**Rationale:** Scanning all `/proc/[pid]/task/[tid]/comm` files can exhaust FD limits.

---

## 🟡 High Priority (Performance & Reliability)

### 4. CPU Frequency Governor Optimization
**File:** NEW - Add governor tuning  
**Issue:** No CPU frequency governor adjustments  
**Impact:** Missing performance opportunity  

**Implementation:**
```cpp
void optimizeGovernors() {
    const std::array<std::string_view, 3> governors = {{
        "performance", "schedutil", "interactive"
    }};
    
    for (int cpu = 0; cpu < detectedCpuCount; ++cpu) {
        std::string govPath = "/sys/devices/system/cpu/cpufreq/policy" + 
                             std::to_string(cpu) + "/scaling_governor";
        // Set to schedutil for balanced performance/efficiency
        writeSysFile(govPath, "schedutil");
    }
}
```

**Rationale:** Governor selection significantly impacts performance responsiveness.

---

### 5. Thermal Throttling Awareness
**File:** `src/main.cpp`  
**Issue:** No thermal state monitoring before aggressive optimizations  
**Location:** `optimizeSystem()` function  
**Impact:** May worsen thermal throttling scenarios  

**Fix:** Add thermal check:
```cpp
bool isThermalThrottling() {
    std::string thermalZone = readSysFile("/sys/class/thermal/thermal_zone0/temp");
    if (!thermalZone.empty()) {
        int temp = std::stoi(thermalZone) / 1000; // Convert to Celsius
        return temp > 75; // Throttle above 75°C
    }
    return false;
}
```

**Rationale:** Aggressive scheduling during thermal events can cause instability.

---

### 6. Process Lifetime Validation
**File:** `src/main.cpp`  
**Issue:** Race condition between getting TID list and applying affinity  
**Location:** Lines 293-300, 317-320  
**Impact:** Wasted syscalls on terminated threads  

**Fix:** Validate thread exists before syscall:
```cpp
for (pid_t tid : tids) {
    std::string statusPath = "/proc/" + std::to_string(pid) + "/task/" + std::to_string(tid) + "/status";
    if (!fs::exists(statusPath)) continue; // Thread died
    
    if (setAffinitySyscall(tid, mask)) {
        optimized++;
    }
}
```

**Rationale:** Processes/threads can terminate between enumeration and optimization.

---

### 7. Configurable Optimization Profiles
**File:** NEW - Add config system  
**Issue:** Hardcoded optimization parameters (nice values, RT priorities)  
**Impact:** No user customization for different use cases  

**Implementation:** Create `/data/adb/modules/cpu_hex/config.conf`:
```ini
# CPU-Hex Configuration
# Created by MK43

# Profile: balanced, performance, battery
profile=balanced

# Nice values (-20 to 19)
high_prio_nice=-10
low_prio_nice=5

# RT priority (1-99, 0 disables)
rt_priority=50

# Enable IRQ optimization
irq_optimization=true

# Launcher optimization
launcher_optimization=true
```

**Rationale:** Different users have different needs (gaming vs battery life).

---

## 🟢 Medium Priority (Features & UX)

### 8. Statistics & Metrics Export
**File:** `src/main.cpp`  
**Issue:** No visibility into optimization effectiveness  
**Impact:** Users can't measure impact  

**Implementation:** Add stats logging:
```cpp
struct OptimizationStats {
    int processesOptimized = 0;
    int threadsOptimized = 0;
    int failures = 0;
    std::chrono::milliseconds executionTime;
};

// Log summary at end:
Logger::log("=== Optimization Summary ===");
Logger::log("Processes: " + std::to_string(stats.processesOptimized));
Logger::log("Threads: " + std::to_string(stats.threadsOptimized));
Logger::log("Failures: " + std::to_string(stats.failures));
Logger::log("Duration: " + std::to_string(stats.executionTime.count()) + "ms");
```

**Rationale:** Quantifiable metrics help users understand module value.

---

### 9. Boot Time Optimization
**File:** `service.sh`  
**Issue:** Fixed 15-second delay after boot completion  
**Location:** Line 21  
**Impact:** Unnecessary boot delay on fast devices  

**Fix:** Dynamic wait based on critical services:
```bash
wait_for_services() {
    local services="zygote surfaceflinger system_server"
    local timeout=60
    local elapsed=0
    
    while [ $elapsed -lt $timeout ]; do
        local all_running=true
        for svc in $services; do
            if ! pgrep -f "$svc" >/dev/null 2>&1; then
                all_running=false
                break
            fi
        done
        
        $all_running && return 0
        sleep 2
        elapsed=$((elapsed + 2))
    done
}
```

**Rationale:** Wait for actual service readiness instead of arbitrary timer.

---

### 10. Update Notification System
**File:** `service.sh`  
**Issue:** No update checking mechanism  
**Impact:** Users unaware of new versions  

**Implementation:** Add background update check:
```bash
check_update() {
    local current_version="3.0.0"
    local latest=$(curl -s https://api.github.com/repos/MK43/CPU-Hex/releases/latest | grep tag_name | cut -d'"' -f4)
    
    if [ "$latest" != "$current_version" ] && [ -n "$latest" ]; then
        echo "[CPU-Hex] Update available: $latest" >> "$MODPATH/logs/main.log"
        # Optionally notify via toast or notification
    fi
}
```

**Rationale:** Keeps users informed about security updates and new features.

---

### 11. ARM Scheduling Hints
**File:** `src/main.cpp`  
**Issue:** No ARM-specific scheduling hints (EAS - Energy Aware Scheduling)  
**Impact:** Missing platform-specific optimizations  

**Implementation:**
```cpp
void applyArmHints() {
    // Boost hint for foreground tasks
    writeSysFile("/proc/vendor_sched/sched_boost", "1");
    
    // Prefer high-capacity CPUs for RT tasks
    writeSysFile("/proc/vendor_sched/prefer_high_cap", "1");
}
```

**Rationale:** Vendor kernels often expose EAS tuning interfaces.

---

## 🔵 Low Priority (Polish & Documentation)

### 12. Unit Tests for Core Functions
**File:** NEW - `tests/` directory  
**Issue:** No automated testing  
**Impact:** Regression risk during future changes  

**Implementation:** Create test suite for:
- PID validation edge cases
- CPU mask generation logic
- File I/O error handling
- Regex pattern matching

**Rationale:** Ensures stability across versions.

---

### 13. Memory-Mapped File Reading
**File:** `src/main.cpp`  
**Issue:** Standard file I/O for `/proc` files  
**Impact:** Minor performance overhead  

**Fix:** Use memory-mapped I/O for frequently-read files:
```cpp
std::string readFileMMAP(const std::string& path) {
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return {};
    
    struct stat sb;
    if (fstat(fd, &sb) < 0) {
        close(fd);
        return {};
    }
    
    char* mapped = reinterpret_cast<char*>(mmap(nullptr, sb.st_size, PROT_READ, MAP_PRIVATE, fd, 0));
    close(fd);
    
    if (mapped == MAP_FAILED) return {};
    
    std::string content(mapped, sb.st_size);
    munmap(mapped, sb.st_size);
    return content;
}
```

**Rationale:** Reduces syscall overhead for bulk `/proc` reads.

---

### 14. Enhanced README Examples
**File:** `README.md`  
**Issue:** Limited real-world usage examples  
**Impact:** Users don't understand expected behavior  

**Add:**
- Sample log output
- Before/after performance benchmarks
- Troubleshooting guide
- FAQ section

**Rationale:** Better documentation reduces support burden.

---

### 15. Build Script Improvements
**File:** `build.sh`  
**Issue:** No build caching, always rebuilds all ABIs  
**Impact:** Slow iteration during development  

**Fix:** Add incremental build support:
```bash
# Add --abi flag for single-ABI builds
# Add --clean flag for full rebuild
# Add --release/--debug flags
```

**Rationale:** Faster development cycles.

---

## Implementation Roadmap

### Phase 1: Critical Fixes (Week 1)
1. ✅ Scheduler error handling
2. ✅ Regex caching
3. ✅ FD limit handling

### Phase 2: Performance Enhancements (Week 2)
4. ✅ CPU governor optimization
5. ✅ Thermal awareness
6. ✅ Process lifetime validation

### Phase 3: User Features (Week 3)
7. ✅ Configuration system
8. ✅ Statistics export
9. ✅ Boot time optimization

### Phase 4: Polish (Week 4)
10. ✅ Update notifications
11. ✅ ARM-specific hints
12. ✅ Documentation improvements

---

## Risk Assessment

| Change | Risk Level | Mitigation |
|--------|------------|------------|
| Syscall error handling | Low | Backward compatible |
| Regex caching | Low | Thread-safe implementation |
| Thermal monitoring | Medium | Graceful fallback if unavailable |
| Config system | Medium | Default values ensure safe operation |
| Governor tuning | High | Optional, disabled by default |

---

## Success Metrics

- **Performance:** 20% reduction in optimization cycle time
- **Reliability:** 99%+ success rate for affinity operations
- **User Satisfaction:** Clear metrics in logs showing impact
- **Maintainability:** Comprehensive error logging for debugging

---

## Conclusion

The CPU-Hex module is already production-ready with excellent security foundations. These improvements focus on:
1. **Hardening** error handling for edge cases
2. **Optimizing** performance-critical paths
3. **Enhancing** user experience with configurability
4. **Documenting** behavior for transparency

Prioritize critical fixes first, then implement features based on user feedback.

---

**Created by MK43**  
**License:** MIT
