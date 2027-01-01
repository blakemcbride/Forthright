#!/bin/sh
# Each test in cases.txt is "source => expected output".  Error text counts as
# output.  "\n" in the source is a line break.
forthright=${1:-./forthright}
dir=$(dirname "$0")
pass=0 fail=0
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "${tmp:?}"' EXIT
mkdir -p "$tmp/d/sub"
while IFS= read -r line; do
    case $line in ''|'#'*) continue ;; esac
    src=${line%% => *}
    want=${line#* => }
    src=$(printf '%s' "$src" | sed "s|@T|$tmp|g")
    want=$(printf '%s' "$want" | sed "s|@T|$tmp|g")
    got=$(printf '%b\n' "$(printf '%s' "$src" | sed 's/\\ /\\\\ /g')" |
          timeout 5 "$forthright" - 2>&1 | tr -s '\n' ' ' | tr -s ' ' | sed 's/ *$//')
    if [ "$got" = "$want" ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        printf 'FAIL: %s\n  want: %s\n  got:  %s\n' "$src" "$want" "$got"
    fi
done < "$dir/cases.txt"
# Script arguments, standard input and exit status.
printf 'args . read-line . read-line . read-line .\n3 halt\n' > "$tmp/script"
got=$(printf 'one\ntwo' | "$forthright" "$tmp/script" x "y z"; echo $?)
if [ "$got" = '[ "x" "y z" ] "one" "two" nil 3' ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: script: $got"
fi
# The version is the same everywhere.
v=$(sed -n 's/^#define FORTHRIGHT_VERSION "\(.*\)"$/\1/p' "$dir/../src/forthright.h")
if [ -n "$v" ] && [ "$("$forthright" --version)" = "Forthright $v" ] &&
   grep -qF "Forthright version $v." "$dir/../manual/forthright.tex" &&
   grep -qF "name=\"Forthright\" version=\"$v.0.0\"" "$dir/../windows/forthright.manifest"; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: version $v"
fi
# A long message is shown whole.
got=$(echo '"" 300 pad-left "x" & throw' | "$forthright" - 2>&1 | wc -c)
if [ "$got" -eq 307 ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: long message: $got bytes"
fi
# A zero byte in standard input.
got=$(printf '1 .\n\0 2 .\n' | "$forthright" - 2>&1; echo $?)
if [ "$got" = 'standard input is not a source file
1' ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: zero byte: $got"
fi
got=$(printf '5\n: f\n1 .\0 2 .\n.s\n' | "$forthright" 2>&1 | tr '\n' ' ')
if [ "$got" = '>  ok > ... the line has a zero byte in it > <0>  ok >  ' ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL: zero byte at the prompt: $got"
fi
# Output that cannot be written.
if [ -w /dev/full ]; then
    for src in '1 .' '1 . bye' '1 . 0 halt'; do
        if echo "$src" | "$forthright" - > /dev/full 2>/dev/null; then
            fail=$((fail + 1))
            echo "FAIL: lost output: $src"
        else
            pass=$((pass + 1))
        fi
    done
fi
# A link that leads nowhere is still in the way of a new name.  Wine hides
# such a Unix link from programs, so tests/wine.sh sets NO_LINKS.
if [ -z "$NO_LINKS" ] && ln -s nowhere "$tmp/link" 2>/dev/null && [ -L "$tmp/link" ] && echo 1 > "$tmp/file"; then
    got=$(echo "\"$tmp/file\" \"$tmp/link\" rename-file" | "$forthright" - 2>&1)
    case $got in
    *'exists already') pass=$((pass + 1)) ;;
    *) fail=$((fail + 1)); echo "FAIL: dangling link: $got" ;;
    esac
fi
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
