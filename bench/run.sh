#!/bin/bash
# Best of three runs, in seconds of user time.
cd "$(dirname "$0")" || exit 1
TIMEFORMAT=%U
best() { for _ in 1 2 3; do { time timeout 60 "$@" >/dev/null; } 2>&1; done | sort -n | head -1; }
printf '%-8s %10s %8s %8s\n' test forthright python ratio
for t in fib loop mandel sieve text; do
    a=$(timeout 15 ../forthright $t.fr) b=$(timeout 60 python3 $t.py)
    [ "${a% *}" = "$b" ] || [ "$a" = "$b " ] || echo "$t: results differ: $a / $b"
    f=$(best ../forthright $t.fr) p=$(best python3 $t.py)
    printf '%-8s %10s %8s %8s\n' $t "$f" "$p" "$(awk "BEGIN{printf \"%.2f\", $f/$p}")"
done
