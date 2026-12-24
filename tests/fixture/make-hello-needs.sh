#!/bin/sh
# make-hello-needs.sh hpkg|deb ARCH: build the release for Power Depot's forge-companion
# check, in the current directory: hello 1.0.2, which needs a library that only the same
# release has, that library, and a devel package of it that nothing needs.
#   hpkg: hello-1.0.2-1-ARCH.hpkg (requires lib:libhello), hello_lib-1.0.0-1-ARCH.hpkg
#         (provides lib:libhello), hello_lib_devel-1.0.0-1-ARCH.hpkg
#   deb:  hello_1.0.2-1_ARCH.deb (Depends: libhello1), libhello1_1.0.0-1_ARCH.deb,
#         libhello-dev_1.0.0-1_ARCH.deb
# hpkg needs Haiku's "package" tool (on Haiku, or the arm64 sysroot's host tools);
# deb needs dpkg-deb.
set -eu
KIND=$1 ARCH=$2
OUT=$(pwd)

hpkg() {	# NAME VERSION PROVIDES REQUIRES
	T=$(mktemp -d /tmp/hello-XXXXXX)
	mkdir -p "$T/data/hello"
	echo "$1 $2" > "$T/data/hello/$1"
	cat > "$T/.PackageInfo" <<INFO
name		$1
version		$2-1
architecture	$ARCH
summary		"Test package for Power Depot"
description	"Used by Power Depot's forge-companion check."
packager	"Power Depot tests"
vendor		"Power Depot"
copyrights	{ "2026 Power Depot" }
licenses	{ "MIT" }
provides	{ $1 = $2 $3 }
requires	{ haiku >= r1~beta6 $4 }
INFO
	rm -f "$OUT/$1-$2-1-$ARCH.hpkg"
	package create -C "$T" "$OUT/$1-$2-1-$ARCH.hpkg"
	rm -rf "$T"
	echo "built $1-$2-1-$ARCH.hpkg"
}

deb() {		# NAME VERSION APP(yes/no) DEPENDS
	T=$(mktemp -d /tmp/hello-XXXXXX)
	chmod 755 "$T"
	mkdir -p "$T/DEBIAN" "$T/usr/share/hello"
	echo "$1 $2" > "$T/usr/share/hello/$1"
	if [ "$3" = yes ]; then		# Power Depot lists only packages with an app in /system/apps
		mkdir -p "$T/system/apps"
		printf '#!/bin/sh\necho "%s %s"\n' "$1" "$2" > "$T/system/apps/$1"
		chmod 755 "$T/system/apps/$1"
	fi
	{
		echo "Package: $1"; echo "Version: $2-1"; echo "Architecture: $ARCH"
		echo "Maintainer: Power Depot tests <noreply@example.com>"
		echo "Section: misc"; echo "Priority: optional"
		[ -z "$4" ] || echo "Depends: $4"
		echo "Description: Test package for Power Depot"
		echo " Used by Power Depot's forge-companion check."
	} > "$T/DEBIAN/control"
	rm -f "$OUT/$1_$2-1_$ARCH.deb"
	dpkg-deb --root-owner-group --build "$T" "$OUT/$1_$2-1_$ARCH.deb" >/dev/null
	rm -rf "$T"
	echo "built $1_$2-1_$ARCH.deb"
}

case $KIND in
hpkg)
	hpkg hello 1.0.2 "cmd:hello" "lib:libhello >= 1"
	hpkg hello_lib 1.0.0 "lib:libhello = 1.0.0" ""
	hpkg hello_lib_devel 1.0.0 "devel:libhello = 1.0.0" "hello_lib == 1.0.0-1" ;;
deb)
	deb hello 1.0.2 yes "libhello1 (>= 1.0)"
	deb libhello1 1.0.0 no ""
	deb libhello-dev 1.0.0 no "libhello1 (= 1.0.0-1)" ;;
*)
	echo "usage: make-hello-needs.sh hpkg|deb ARCH" >&2; exit 2 ;;
esac
