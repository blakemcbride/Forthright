#!/bin/sh
# Run the examples in README.md and MANUAL.md.  In each ```forth block, "\ => text" says what
# the block prints at that point; all the output of a block is compared.
forthright=${1:-./forthright}
top=$(dirname "$0")/..
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "${tmp:?}"' EXIT
awk -v d="$tmp" '
    /^```forth/ { n++; on = 1; next }
    /^```/      { on = 0 }
    on { print > (d "/" n ".fr")
         i = index($0, "\\ => ")
         if (i) print substr($0, i + 5) > (d "/" n ".want") }' "$top/README.md" "$top/MANUAL.md"
pass=0 fail=0
for f in "$tmp"/*.fr; do
    b=${f%.fr}
    [ -f "$b.want" ] || : > "$b.want"
    got=$(cd "$tmp" && timeout 5 "$forthright" - < "$f" 2>&1 | tr -s '\n ' ' ' | sed 's/^ //; s/ $//')
    want=$(tr -s '\n ' ' ' < "$b.want" | sed 's/^ //; s/ $//')
    if [ "$got" = "$want" ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL: example $(basename "$b"), counting from the start of README.md"
        cat "$f"
        echo "  want: $want"
        echo "  got:  $got"
    fi
done
echo "README and manual: $pass examples passed, $fail failed"
[ "$fail" -eq 0 ] && [ "$pass" -gt 0 ]
