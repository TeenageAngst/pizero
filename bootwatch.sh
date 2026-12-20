#!/bin/sh
# boot watcher: snapshot process tree every 0.5s for the first ~115s (tmpfs log)
L=/run/bootwatch.log
: > "$L"
end=$(( $(date +%s) + 115 ))
while [ "$(date +%s)" -lt "$end" ]; do
    ps -eo pid,ppid,etimes,args --no-headers >> "$L" 2>/dev/null
    sleep 0.5
done
echo "watch-done $(date '+%T')" >> "$L"
