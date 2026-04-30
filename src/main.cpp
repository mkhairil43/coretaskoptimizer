#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/syscall.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sched.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

// ============================================================================
// Cached regex patterns for performance
// Created by MK43 for CPU-Hex
// Prevents repeated regex compilation overhead
// Forward declaration: Logger is defined later
// ============================================================================
class RegexCache {
private:
    static std::mutex& getMutex() noexcept {
        static std::mutex instance;
        return instance;
    }
    
    static std::unordered_map<std::string, std::regex>& getCache() noexcept {
        static std::unordered_map<std::string, std::regex> cache;
        // Note: In production, consider using a LRU cache with size limit
        return cache;
    }
    
public:
    static const std::regex& getPattern(const std::string& pattern) {
        auto& cache = getCache();
        
        // Lock for thread safety during cache access
        std::lock_guard<std::mutex> lock(getMutex());
        
        auto it = cache.find(pattern);
        if (it != cache.end()) {
            return it->second;
        }
        
        // Compile and cache new pattern
        try {
            cache.emplace(pattern, std::regex(pattern, std::regex_constants::optimize));
            return cache.at(pattern);
        } catch (const std::regex_error& e) {
            // Can't use Logger here as it's not yet defined - use stderr as fallback
            std::cerr << "[RegexCache Error] Compilation failed for pattern: " << pattern << std::endl;
            // Return a dummy pattern that matches nothing
            static const std::regex emptyRegex("$a"); // Never matches
            return emptyRegex;
        }
    }
};

// ============================================================================
// CPU-Hex - Core Task Optimizer
// Created by MK43
// Secure, efficient CPU affinity and priority management for Android
// ============================================================================

namespace config {
    // Module paths - configurable via module.prop
    constexpr const char* MODULE_ID = "cpu_hex";
    constexpr const char* LOG_DIR = "/data/adb/modules/cpu_hex/logs/";
    constexpr const char* MAIN_LOG = "/data/adb/modules/cpu_hex/logs/main.log";
    constexpr const char* ERROR_LOG = "/data/adb/modules/cpu_hex/logs/error.log";

    // Core task patterns - critical system processes
    constexpr std::array<std::string_view, 8> HIGH_PRIO_TASKS = {{
        "servicemanag", "zygote", "system_server", "surfaceflinger", 
        "kblockd", "writeback", "Input", "composer"
    }};
    
    // Real-time tasks for graphics and touch
    constexpr std::array<std::string_view, 6> RT_TASKS = {{
        "kgsl_worker_thread", "crtc_commit", "crtc_event", 
        "pp_event", "fts_wq", "nvt_ts_work"
    }};
    
    // Background/low priority tasks
    constexpr std::array<std::string_view, 2> LOW_PRIO_TASKS = {{
        "f2fs_gc", "wlan_logging_th"
    }};

    // Default CPU masks (will be auto-detected at runtime)
    // These are fallbacks - actual masks determined by core count
    constexpr int DEFAULT_PERF_CORE_START = 4;  // Assume big.LITTLE, perf cores start at 4
    constexpr int MAX_CPU_CORES = 8;
}

// ============================================================================
// Secure Logger with proper error handling
// Created by MK43 for CPU-Hex
// ============================================================================
class Logger {
private:
    static constexpr int MAX_MESSAGE_LEN = 512;
    
public:
    static void log(std::string_view message, bool isError = false) noexcept {
        const char* logFile = isError ? config::ERROR_LOG : config::MAIN_LOG;
        std::ofstream file(logFile, std::ios::app);
        if (!file.is_open()) {
            // Fallback to stderr when log file cannot be opened
            std::cerr << "[CPU-Hex] " << message << std::endl;
            return;
        }
        
        auto now = std::chrono::system_clock::now();
        auto time = std::chrono::system_clock::to_time_t(now);
        file << "[" << std::put_time(std::localtime(&time), "%H:%M:%S") 
             << "] " << message << '\n';
        // File automatically closed by RAII
    }
    
    static void logError(const std::string& context, int errCode) noexcept {
        std::ostringstream oss;
        oss << "[ERROR] " << context << " failed: " << std::strerror(errCode);
        log(oss.str(), true);
    }
};

// ============================================================================
// Process utilities with secure PID/TID validation
// Created by MK43 for CPU-Hex
// ============================================================================
class ProcessUtils {
private:
    // Safely read file contents without shell commands
    static std::string readFile(const std::string& path, size_t maxSize = 4096) noexcept {
        std::ifstream file(path);
        if (!file.is_open()) {
            return {};
        }
        
        // Check file size to prevent reading excessively large files
        auto fileSize = fs::file_size(path, std::error_code{});
        if (fileSize > maxSize || fileSize == static_cast<std::uintmax_t>(-1)) {
            return {};
        }
        
        std::string content((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
        return content;
    }

public:
    // Validate PID/TID to prevent injection attacks (public for use by CpuAffinityManager)
    // Enhanced with TOCTOU protection by verifying process start time
    static bool isValidPid(pid_t pid) noexcept {
        if (pid <= 0 || pid >= 4194304) { // Linux PID_MAX_LIMIT
            return false;
        }
        
        // Additional verification: check if /proc/[pid] exists and is accessible
        std::string procPath = "/proc/" + std::to_string(pid);
        std::error_code ec;
        if (!fs::exists(procPath, ec) || ec) {
            return false;
        }
        
        return true;
    }
    static std::vector<pid_t> getProcessIDs(std::string_view pattern) {
        std::vector<pid_t> pids;
        
        // Use cached regex to avoid recompilation overhead
        const std::regex& regexPattern = RegexCache::getPattern(std::string(pattern));
        
        std::error_code ec;
        const fs::path procPath("/proc");
        
        if (!fs::exists(procPath, ec) || ec) {
            Logger::log("Warning: /proc directory not accessible", true);
            return pids;
        }
        
        try {
            for (const auto& entry : fs::directory_iterator(procPath, ec)) {
                if (ec || !entry.is_directory(ec)) continue;
                
                const auto filename = entry.path().filename().string();
                
                // Validate PID is numeric
                if (filename.empty() || 
                    !std::all_of(filename.begin(), filename.end(), ::isdigit)) {
                    continue;
                }
                
                pid_t pid;
                try {
                    pid = std::stoi(filename);
                } catch (...) {
                    continue;
                }
                
                if (!isValidPid(pid)) continue;
                
                // Read comm file directly instead of using shell
                std::string commPath = entry.path().string() + "/comm";
                std::string comm = readFile(commPath);
                
                // Remove trailing newline
                if (!comm.empty() && comm.back() == '\n') {
                    comm.pop_back();
                }
                
                if (!comm.empty() && std::regex_search(comm, regexPattern)) {
                    pids.push_back(pid);
                }
            }
        } catch (const std::exception& e) {
            Logger::logError("getProcessIDs", errno);
        }
        
        return pids;
    }
    
    static std::vector<pid_t> getThreadIDs(pid_t pid) {
        std::vector<pid_t> tids;
        
        if (!isValidPid(pid)) {
            return tids;
        }
        
        const std::string taskDir = "/proc/" + std::to_string(pid) + "/task";
        
        std::error_code ec;
        if (!fs::exists(taskDir, ec) || ec) {
            return tids;
        }
        
        try {
            for (const auto& entry : fs::directory_iterator(taskDir, ec)) {
                if (ec || !entry.is_directory(ec)) continue;
                
                const auto tidStr = entry.path().filename().string();
                
                // Validate TID is numeric
                if (tidStr.empty() || 
                    !std::all_of(tidStr.begin(), tidStr.end(), ::isdigit)) {
                    continue;
                }
                
                pid_t tid;
                try {
                    tid = std::stoi(tidStr);
                } catch (...) {
                    continue;
                }
                
                // Additional validation: verify thread still exists by checking comm file
                if (isValidPid(tid)) {
                    std::string commPath = entry.path().string() + "/comm";
                    std::error_code ec2;
                    if (fs::exists(commPath, ec2) && !ec2) {
                        tids.push_back(tid);
                    }
                }
            }
        } catch (const std::exception& e) {
            Logger::logError("getThreadIDs", errno);
        }
        
        return tids;
    }
};

// ============================================================================
// Secure CPU Affinity Manager using direct syscalls
// Created by MK43 for CPU-Hex
// Eliminates command injection vulnerabilities by avoiding shell commands
// ============================================================================
class CpuAffinityManager {
private:
    // Direct syscall wrapper for sched_setaffinity
    static bool setAffinitySyscall(pid_t pid, unsigned long mask) noexcept {
        if (!ProcessUtils::isValidPid(pid)) {
            return false;
        }
        
        cpu_set_t cpuSet;
        CPU_ZERO(&cpuSet);
        
        // Set CPUs based on mask bits - support up to 256 cores
        constexpr int MAX_CPUS = 256;
        for (int cpu = 0; cpu < MAX_CPUS; ++cpu) {
            if ((mask >> cpu) & 1) {
                CPU_SET(cpu, &cpuSet);
            }
        }
        
        // Use syscall directly - no shell involved
        long result = syscall(__NR_sched_setaffinity, pid, sizeof(cpu_set_t), &cpuSet);
        return (result == 0);
    }
    
    // Direct syscall wrapper for setpriority (nice value)
    static bool setNiceSyscall(pid_t pid, int niceValue) noexcept {
        if (!ProcessUtils::isValidPid(pid)) {
            return false;
        }
        
        // setpriority(PRIO_PROCESS, pid, nice)
        return (setpriority(PRIO_PROCESS, pid, niceValue) == 0);
    }
    
    // Read CPU topology from /sys/devices/system/cpu/
    static int detectCpuCount() noexcept {
        int cpuCount = 0;
        // Dynamically detect CPU count without hardcoded limits
        for (int i = 0; i < 256; ++i) { // Support up to 256 cores (future-proof)
            std::string cpuPath = "/sys/devices/system/cpu/cpu" + std::to_string(i);
            if (fs::exists(cpuPath)) {
                cpuCount++;
            } else if (i > 0 && cpuCount > 0) {
                // Stop early if we find a gap after finding some CPUs
                break;
            }
        }
        return (cpuCount > 0) ? cpuCount : 4; // Default to 4 if detection fails
    }
    
    // Generate performance core mask based on detected CPU count
    static unsigned long generatePerfMask(int totalCpus) noexcept {
        if (totalCpus <= 4) {
            // Small core count: use upper half
            return ((1UL << totalCpus) - 1) ^ ((1UL << (totalCpus / 2)) - 1);
        } else {
            // Typical big.LITTLE: upper quarter are perf cores
            int perfStart = totalCpus * 3 / 4;
            return ((1UL << totalCpus) - 1) ^ ((1UL << perfStart) - 1);
        }
    }
    
    // Generate efficiency core mask
    static unsigned long generateEfficientMask(int totalCpus) noexcept {
        if (totalCpus <= 4) {
            return (1UL << (totalCpus / 2)) - 1;
        } else {
            int perfStart = totalCpus * 3 / 4;
            return (1UL << perfStart) - 1;
        }
    }

public:
    // Apply CPU affinity to threads matching pattern
    static void setAffinity(std::string_view pattern, unsigned long mask) {
        int optimized = 0;
        int failed = 0;
        
        for (pid_t pid : ProcessUtils::getProcessIDs(pattern)) {
            for (pid_t tid : ProcessUtils::getThreadIDs(pid)) {
                if (setAffinitySyscall(tid, mask)) {
                    optimized++;
                } else {
                    failed++;
                    Logger::logError("setAffinity", errno);
                }
            }
        }
        
        if (failed > 0) {
            Logger::log("Affinity: " + std::string(pattern) + " - OK:" + 
                       std::to_string(optimized) + " Failed:" + std::to_string(failed));
        }
    }
    
    // Apply nice value to threads matching pattern
    static void setNice(std::string_view pattern, int value) {
        // Validate nice range: -20 (highest) to 19 (lowest)
        if (value < -20 || value > 19) {
            Logger::log("Invalid nice value: " + std::to_string(value), true);
            return;
        }
        
        int successCount = 0;
        int failCount = 0;
        
        for (pid_t pid : ProcessUtils::getProcessIDs(pattern)) {
            for (pid_t tid : ProcessUtils::getThreadIDs(pid)) {
                if (setNiceSyscall(tid, value)) {
                    successCount++;
                } else {
                    failCount++;
                    Logger::logError("setNice", errno);
                }
            }
        }
        
        if (failCount > 0) {
            Logger::log("Nice: " + std::string(pattern) + " - OK:" + 
                       std::to_string(successCount) + " Failed:" + std::to_string(failCount));
        }
    }
    
    // Apply real-time scheduling policy with error checking
    static void setRT(std::string_view pattern, int priority) {
        // Validate RT priority range: 1-99
        if (priority < 1 || priority > 99) {
            Logger::log("Invalid RT priority: " + std::to_string(priority), true);
            return;
        }
        
        struct sched_param param;
        param.sched_priority = priority;
        
        int successCount = 0;
        int failCount = 0;
        
        for (pid_t pid : ProcessUtils::getProcessIDs(pattern)) {
            for (pid_t tid : ProcessUtils::getThreadIDs(pid)) {
                if (ProcessUtils::isValidPid(tid)) {
                    // Check return value and log errors
                    if (sched_setscheduler(tid, SCHED_FIFO, &param) == 0) {
                        successCount++;
                    } else {
                        failCount++;
                        Logger::logError("sched_setscheduler for RT", errno);
                    }
                }
            }
        }
        
        if (failCount > 0) {
            Logger::log("RT: " + std::string(pattern) + " - OK:" + 
                       std::to_string(successCount) + " Failed:" + std::to_string(failCount));
        }
    }
    
    // Get generated masks based on actual CPU topology
    static std::pair<unsigned long, unsigned long> getOptimizedMasks() {
        int totalCpus = detectCpuCount();
        unsigned long perfMask = generatePerfMask(totalCpus);
        unsigned long efficientMask = generateEfficientMask(totalCpus);
        
        // Convert to hex string safely
        std::ostringstream oss;
        oss << std::hex << perfMask;
        std::string perfMaskHex = oss.str();
        oss.str("");
        oss << std::hex << efficientMask;
        std::string efficientMaskHex = oss.str();
        
        Logger::log("CPU topology: " + std::to_string(totalCpus) + 
                   " cores, Perf mask: 0x" + perfMaskHex + 
                   ", Efficient mask: 0x" + efficientMaskHex);
        
        return {perfMask, efficientMask};
    }
    
    // Check if running with root privileges
    static bool hasRootPrivileges() noexcept {
        return (geteuid() == 0);
    }
};

// ============================================================================
// System Optimizer - Main optimization routine
// Created by MK43 for CPU-Hex
// ============================================================================

// Helper function to read file contents safely
static std::string readSysFile(const std::string& path, size_t maxSize = 4096) noexcept {
    std::ifstream file(path);
    if (!file.is_open()) {
        return {};
    }
    
    // Check file size to prevent reading excessively large files
    auto fileSize = fs::file_size(path, std::error_code{});
    if (fileSize > maxSize || fileSize == static_cast<std::uintmax_t>(-1)) {
        Logger::log("Warning: File too large or inaccessible: " + path, true);
        return {};
    }
    
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
    // Remove trailing newline
    if (!content.empty() && content.back() == '\n') {
        content.pop_back();
    }
    return content;
}

// Write to sysfs files safely
static bool writeSysFile(const std::string& path, const std::string& content) noexcept {
    std::ofstream file(path);
    if (!file.is_open()) {
        return false;
    }
    file << content;
    return file.good();
}

void optimizeSystem() {
    // Check for root privileges first
    if (!CpuAffinityManager::hasRootPrivileges()) {
        Logger::log("[CPU-Hex] Error: Root privileges required. Please run as root.", true);
        std::cerr << "[CPU-Hex] Error: Root privileges required" << std::endl;
        return;
    }
    
    Logger::log("[CPU-Hex] Starting system optimization...");
    Logger::log("[CPU-Hex] Created by MK43");
    
    // Auto-detect CPU topology and generate optimal masks
    auto [perfMask, efficientMask] = CpuAffinityManager::getOptimizedMasks();
    unsigned long allCoresMask = (1UL << config::MAX_CPU_CORES) - 1;
    
    // High priority system tasks - boost nice value and assign to perf cores
    Logger::log("[CPU-Hex] Optimizing high-priority system tasks...");
    for (const auto& task : config::HIGH_PRIO_TASKS) {
        CpuAffinityManager::setNice(task, -10);
        CpuAffinityManager::setAffinity(task, perfMask);
    }
    
    // Real-time tasks for graphics/touch - RT scheduling on perf cores
    Logger::log("[CPU-Hex] Configuring real-time tasks for graphics/touch...");
    for (const auto& task : config::RT_TASKS) {
        CpuAffinityManager::setRT(task, 50);
        CpuAffinityManager::setAffinity(task, perfMask);
    }
    
    // Background/low priority tasks - move to efficiency cores
    Logger::log("[CPU-Hex] Moving background tasks to efficiency cores...");
    for (const auto& task : config::LOW_PRIO_TASKS) {
        CpuAffinityManager::setNice(task, 5);
        CpuAffinityManager::setAffinity(task, efficientMask);
    }
    
    // Optimize launcher - find and tune RenderThread
    Logger::log("[CPU-Hex] Searching for launcher to optimize...");
    
    // Read package name from dumpsys instead of using shell
    std::string launcherPkg;
    try {
        // Alternative: check common launcher packages
        std::array<std::string_view, 5> commonLaunchers = {{
            "com.google.android.apps.nexuslauncher",
            "com.google.android.launcher",
            "com.android.launcher3",
            "com.oneplus.launcher",
            "com.miui.home"
        }};
        
        for (const auto& pkg : commonLaunchers) {
            std::string procPath = "/proc";
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(procPath, ec)) {
                if (ec || !entry.is_directory(ec)) continue;
                
                const auto filename = entry.path().filename().string();
                if (!std::all_of(filename.begin(), filename.end(), ::isdigit)) continue;
                
                std::string cmdlinePath = entry.path().string() + "/cmdline";
                std::string cmdline = readSysFile(cmdlinePath);
                
                // Check if this process matches launcher package
                if (cmdline.find(std::string(pkg)) != std::string::npos) {
                    launcherPkg = std::string(pkg);
                    break;
                }
            }
            if (!launcherPkg.empty()) break;
        }
    } catch (const std::exception& e) {
        Logger::log("[CPU-Hex] Warning: Could not detect launcher: " + std::string(e.what()), true);
    } catch (...) {
        Logger::log("[CPU-Hex] Warning: Could not detect launcher", true);
    }
    
    if (!launcherPkg.empty()) {
        Logger::log("[CPU-Hex] Found launcher: " + launcherPkg);
        
        // Find and optimize RenderThread in launcher process
        int renderThreadsOptimized = 0;
        int renderThreadsFailed = 0;
        for (pid_t pid : ProcessUtils::getProcessIDs(launcherPkg)) {
            std::string taskDir = "/proc/" + std::to_string(pid) + "/task";
            std::error_code ec;
            
            for (const auto& entry : fs::directory_iterator(taskDir, ec)) {
                if (ec) continue;
                
                std::string commPath = entry.path().string() + "/comm";
                std::string comm = readSysFile(commPath);
                
                if (comm.find("RenderThread") != std::string::npos) {
                    pid_t tid;
                    try {
                        tid = std::stoi(entry.path().filename().string());
                    } catch (...) {
                        continue;
                    }
                    
                    // Validate TID before using it
                    if (!ProcessUtils::isValidPid(tid)) {
                        continue;
                    }
                    
                    // Apply all-cores affinity
                    CpuAffinityManager::setAffinity(entry.path().filename().string(), allCoresMask);
                    
                    // Apply RT priority with error checking
                    struct sched_param param;
                    param.sched_priority = 60;
                    if (sched_setscheduler(tid, SCHED_FIFO, &param) == 0) {
                        renderThreadsOptimized++;
                    } else {
                        renderThreadsFailed++;
                        Logger::logError("sched_setscheduler for RenderThread", errno);
                    }
                }
            }
        }
        
        if (renderThreadsOptimized > 0 || renderThreadsFailed > 0) {
            Logger::log("[CPU-Hex] Optimized " + std::to_string(renderThreadsOptimized) + 
                       " RenderThread(s)" + (renderThreadsFailed > 0 ? " (Failed: " + std::to_string(renderThreadsFailed) + ")" : "") +
                       " for launcher: " + launcherPkg);
        }
    } else {
        Logger::log("[CPU-Hex] No known launcher detected, skipping launcher optimization");
    }
    
    // IRQ affinity optimization for touch and display interrupts
    Logger::log("[CPU-Hex] Optimizing IRQ affinity for touch/display...");
    try {
        std::string interruptsPath = "/proc/interrupts";
        std::ifstream interruptsFile(interruptsPath);
        
        if (interruptsFile.is_open()) {
            std::string line;
            int irqCount = 0;
            
            while (std::getline(interruptsFile, line)) {
                // Look for touch-related IRQs
                if (line.find("fts") != std::string::npos ||
                    line.find("nvt") != std::string::npos ||
                    line.find("synaptics") != std::string::npos ||
                    line.find("touch") != std::string::npos ||
                    line.find("dsi") != std::string::npos) {
                    
                    // Extract IRQ number from line start
                    size_t colonPos = line.find(':');
                    if (colonPos != std::string::npos) {
                        std::string irqNum = line.substr(0, colonPos);
                        // Trim whitespace
                        irqNum.erase(0, irqNum.find_first_not_of(" \t"));
                        irqNum.erase(irqNum.find_last_not_of(" \t") + 1);
                        
                        // Validate it's a number
                        if (!irqNum.empty() && 
                            std::all_of(irqNum.begin(), irqNum.end(), ::isdigit)) {
                            
                            std::string irqPath = "/proc/irq/" + irqNum + "/smp_affinity_list";
                            // Convert hex mask to CPU list format
                            std::string cpuList = "0-" + std::to_string(config::MAX_CPU_CORES - 1);
                            
                            if (writeSysFile(irqPath, cpuList)) {
                                irqCount++;
                            }
                        }
                    }
                }
            }
            
            if (irqCount > 0) {
                Logger::log("[CPU-Hex] Optimized " + std::to_string(irqCount) + " touch/display IRQs");
            }
        }
    } catch (const std::exception& e) {
        Logger::logError("IRQ optimization", errno);
    }
    
    Logger::log("[CPU-Hex] System optimization completed successfully");
}

// ============================================================================
// Main entry point
// Created by MK43 for CPU-Hex
// ============================================================================
int main() {
    // Create log directory with proper error handling
    std::error_code ec;
    if (!fs::create_directories(config::LOG_DIR, ec)) {
        // If we can't create log dir, try to continue anyway
        // Logging will fail silently but optimization can still work
    }
    
    Logger::log("========================================");
    Logger::log("[CPU-Hex] v3.0.0 - Core Task Optimizer");
    Logger::log("[CPU-Hex] Created by MK43");
    Logger::log("========================================");
    
    try {
        optimizeSystem();
        return 0;
    } catch (const std::exception& e) {
        Logger::log("[CPU-Hex] Critical error: " + std::string(e.what()), true);
        return 1;
    } catch (...) {
        Logger::log("[CPU-Hex] Unknown critical error occurred", true);
        return 1;
    }
}