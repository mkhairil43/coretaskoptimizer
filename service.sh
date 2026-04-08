#!/system/bin/sh

# ============================================================================
# CPU-Hex Service Script
# Created by MK43
# ============================================================================

# Module root dir
MODDIR="${0%/*}"
MODPATH="${0%/*}"

# Wait for boot completion with timeout protection
wait_until_boot() {
    local max_wait=120
    local waited=0
    
    while [ "$(getprop sys.boot_completed 2>/dev/null)" != "1" ] && [ $waited -lt $max_wait ]; do
        sleep 2
        waited=$((waited + 2))
    done
    
    # Additional delay for system stability
    sleep 15
}

# Main execution
main() {
    # Wait for system to be ready
    wait_until_boot
    
    # Create log directory
    mkdir -p "$MODPATH/logs" 2>/dev/null
    
    # Execute the optimizer binary
    if [ -f "$MODDIR/bin/cpu_hex" ]; then
        "$MODDIR/bin/cpu_hex" >/dev/null 2>&1
    elif [ -f "$MODDIR/bin/task_optimizer" ]; then
        # Fallback for legacy binary name
        "$MODDIR/bin/task_optimizer" >/dev/null 2>&1
    fi
}

main &
exit 0
