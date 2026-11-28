#!/bin/sh
# make-hello.sh [VERSION...]: build hello-VERSION-1-x86_64.hpkg test packages for
# PowerUp's update tests (default: 1.0.0 1.0.1). Run on Haiku/Renku x86_64, in the
# directory where the packages should go. The package holds bin/hello, a shell
# script that prints its version, and requires only haiku.
set -eu
[ $# -gt 0 ] || set -- 1.0.0 1.0.1
OUT=$(pwd)
for V in "$@"; do
	T=$(mktemp -d /tmp/hello-XXXXXX)
	mkdir -p "$T/bin"
	printf '#!/bin/sh\necho "hello %s"\n' "$V" > "$T/bin/hello"
	chmod 755 "$T/bin/hello"
	cat > "$T/.PackageInfo" <<INFO
name		hello
version		$V-1
architecture	x86_64
summary		"Test package for PowerUp"
description	"Prints its version. Used by PowerUp's install and update tests."
packager	"PowerUp tests"
vendor		"PowerUp"
copyrights	{ "2026 PowerUp" }
licenses	{ "MIT" }
provides	{ hello = $V  cmd:hello }
requires	{ haiku >= r1~beta6 }
INFO
	F="$OUT/hello-$V-1-x86_64.hpkg"
	rm -f "$F"
	package create -C "$T" "$F"
	rm -rf "$T"
	echo "built $F"
done
