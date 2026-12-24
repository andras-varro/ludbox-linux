#!/bin/bash
# mingw-as-load.sh - the MinGW assembler while the PE DLLs build, installed over i686-w64-mingw32-as with
# dpkg-divert (the original stays as i686-w64-mingw32-as.real), so gcc and winebuild both reach it. Every
# register-to-register MOV gets GAS's {load} pseudo-prefix and is encoded in the load form (8A/8B /r) instead
# of GAS's default store form (88/89 /r); both forms do the same. Windows' own DLLs come from MSVC, which uses
# the load form. Copy protections that copy the start of imported API functions into their own memory (code
# splicing) turn each store-form register move into junk, so a program protected that way fails in the copies
# of Wine's functions.
set -euo pipefail
r='%(e?[abcd]x|[abcd][lh]|e?[sd]i|e?[sb]p)'
args=() tmp=()
trap 'rm -f "${tmp[@]}"' EXIT
for a in "$@"; do
    if [[ $a == *.s && -f $a ]]; then
        t=$(mktemp --suffix=.s)
        tmp+=("$t")
        sed -E "s/^([[:space:]]*)(mov[bwl]?[[:space:]]+${r},[[:space:]]*${r}[[:space:]]*)$/\1{load} \2/" "$a" > "$t"
        a=$t
    fi
    args+=("$a")
done
/usr/bin/i686-w64-mingw32-as.real "${args[@]}"
