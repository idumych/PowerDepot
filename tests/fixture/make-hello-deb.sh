#!/bin/sh
# make-hello-deb.sh ARCH [VERSION...]: build hello_VERSION-1_ARCH.deb test packages for
# Power Depot's V\OS install and update tests (default: 1.0.0 1.0.1). Needs dpkg-deb; run
# in the directory where the packages should go. The package holds /system/apps/hello, a
# shell script that prints its version (Power Depot lists only packages with an app in
# /system/apps), and depends on nothing.
set -eu
ARCH=$1; shift
[ $# -gt 0 ] || set -- 1.0.0 1.0.1
OUT=$(pwd)
for V in "$@"; do
	T=$(mktemp -d /tmp/hello-XXXXXX)
	chmod 755 "$T"
	mkdir -p "$T/DEBIAN" "$T/system/apps"
	printf '#!/bin/sh\necho "hello %s"\n' "$V" > "$T/system/apps/hello"
	chmod 755 "$T/system/apps/hello"
	cat > "$T/DEBIAN/control" <<CONTROL
Package: hello
Version: $V-1
Architecture: $ARCH
Maintainer: Power Depot tests <noreply@example.com>
Section: misc
Priority: optional
Homepage: http://example.com/test/hello
Description: Test package for Power Depot
 Prints its version. Used by Power Depot's install and update tests.
CONTROL
	F="$OUT/hello_$V-1_$ARCH.deb"
	rm -f "$F"
	dpkg-deb --root-owner-group --build "$T" "$F" >/dev/null
	rm -rf "$T"
	echo "built $F"
done
