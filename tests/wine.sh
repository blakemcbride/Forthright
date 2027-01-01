#!/bin/sh
# Run the tests on the Windows programs in the directory given, with Wine.  Wine's
# own files go into that directory, so an existing setup is not touched.
dir=$(cd "$1" && pwd)
export WINEPREFIX="$dir/wine" WINEDEBUG=-all WINEDLLOVERRIDES='mscoree,mshtml='
# Without a display, Wine does not look for one.
unset DISPLAY WAYLAND_DISPLAY
# Windows ends lines with a carriage return as well; the tests do not expect it.
cat > "$dir/forthright" <<END
#!/bin/bash
set -o pipefail
wine "$dir/forthright.exe" "\$@" 2>&1 | tr -d '\r'
END
chmod +x "$dir/forthright"
wine cmd /c exit >/dev/null 2>&1        # the first use sets Wine up
fail=0
out=$(wine "$dir/api-test.exe" 2>/dev/null | tr -d '\r')
echo "$out"
case $out in *', 0 failed') ;; *) fail=1 ;; esac
NO_LINKS=1 sh "$(dirname "$0")/run.sh" "$dir/forthright" || fail=1
sh "$(dirname "$0")/manual.sh" "$dir/forthright" || fail=1
exit $fail
