#!/bin/bash
# Fails if a Mach-O file needs anything outside its folder and the system.
#   port/mesa/check_libs.sh <folder or file>...
set -euo pipefail
bad=0
while read -r file; do
    file "$file" | grep -q Mach-O || continue
    echo "$file"
    otool -L "$file" | tail -n +2
    otool -l "$file" | awk '/LC_RPATH/ { getline; getline; print "\trpath " $2 }'
    vtool -show-build "$file" | awk '/minos|sdk/ { printf "\t%s %s\n", $1, $2 }'
    codesign --verify --strict "$file" || bad=1
    if otool -L "$file" | tail -n +2 | awk '{ print $1 }' | grep -vE '^(/usr/lib/|/System/|@rpath/|@loader_path/|@executable_path/)'; then
        echo "error: absolute dependency above"
        bad=1
    fi
    if strings -a "$file" | grep -E '^(/opt/homebrew|/Users/)' | sort -u | head -5 | sed 's/^/\tnote, path in strings: /'; then :; fi
done < <(find "$@" -type f \( -name '*.dylib' -o -perm -100 \))
exit $bad
