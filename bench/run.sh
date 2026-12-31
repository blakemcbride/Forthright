#!/bin/bash
# Best of three runs, in seconds of user time.
cd "$(dirname "$0")" || exit 1
TIMEFORMAT=%U
best() { for _ in 1 2 3; do { time timeout 15 "$@" >/dev/null; } 2>&1; done | sort -n | head -1; }
printf '%-8s %10s %8s %8s\n' test forthright lua ratio
for t in fib loop mandel sieve text; do
    a=$(timeout 15 ../forthright $t.fr) b=$(timeout 15 lua $t.lua)
    [ "${a% *}" = "$b" ] || [ "$a" = "$b " ] || echo "$t: results differ: $a / $b"
    f=$(best ../forthright $t.fr) l=$(best lua $t.lua)
    printf '%-8s %10s %8s %8s\n' $t "$f" "$l" "$(awk "BEGIN{printf \"%.2f\", $f/$l}")"
done
