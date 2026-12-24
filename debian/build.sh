#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# debian/build.sh [OUT]: build the Debian package of the committed HEAD in a
# throwaway debian:forky container for this machine's architecture, into OUT
# (default ../teleling-deb). The arm64 package comes from GitHub Actions, which
# runs this on an arm64 machine. Uncommitted changes are not part of the build.
#
# The container uses the package sources of the phone image: Debian testing,
# Mobian (source and key from mobian-archive-keyring in Debian) and the APT
# registry tuxling on Codeberg (key debian/tuxling-registry.asc, fingerprint
# F0D85C02BABC5EF196CD5622702460EA27D00B4F), pinned to 1001 for what it builds for
# the architecture, so that its versions of Qt, KDE Frameworks and the rest win
# as they do on the phone.
#
# The version is <project version in CMakeLists.txt>+git<commit date UTC,
# YYYYMMDD.HHMMSS>.g<commit>, so every later commit builds a higher version.
# Before the build the container vendors every crate of core/Cargo.lock plus
# cxxbridge-cmd in the version of cxx with its own Cargo.lock
# (corrosion_add_cxxbridge runs "cargo install cxxbridge-cmd" when no matching
# cxxbridge is installed) into vendor/, with .cargo/config.toml pointing cargo
# there; the package build itself runs cargo offline (debian/rules).
#
# With TUXLING=OFF it builds for any Debian system instead: against Debian
# testing alone, without the extensions for tuxling (build profile
# pkg.teleling.notuxling), as version ...~generic, below the other one.
#
# The tests run during the package build (NOCHECK=1 leaves them out).
#
# Environment:
#   IMAGE             container image (default debian:$SUITE); give a digest
#                     to build for another architecture than the local tag
#   SUITE             Debian suite (default forky)
#   TELELING_API_ID, TELELING_API_HASH
#                     Teleling's own credentials for the Telegram API, built
#                     into the program; without them only the demo mode runs
#                     (never written to a log: the build fails if they are)
#   TUXLING           ON (default) or OFF, see above
#   NOCHECK           1: do not build and run the tests
#   TELELING_EXTRA_DEBS  host directory with packages to install before the
#                     build dependencies: lull-dev where the registry tuxling
#                     has none for the architecture (amd64); default: none
#   TELELING_CARGO_HOME  host directory kept as cargo home for vendoring (cache
#                     of downloaded crates); default: none
#   TELELING_SCCACHE_DIR host directory kept as sccache cache (Rust, C and C++
#                     objects); default: none, no compiler cache
#   SCCACHE_CACHE_SIZE  size limit of that cache (default 3G)
#   DOCKER_RUN_OPTS   further options of docker run, e.g. "--memory 6g"
#   PARALLEL          parallel build jobs (default: number of CPUs); fewer
#                     when the memory limit is below about 1 GB per job
set -euo pipefail
cd "$(dirname "$0")/.."
ARCH=${ARCH:-$(case $(uname -m) in aarch64) echo arm64 ;; x86_64) echo amd64 ;; *) uname -m ;; esac)}
SUITE=${SUITE:-forky}
IMAGE=${IMAGE:-debian:$SUITE}
OUT=$(mkdir -p "${1:-../teleling-deb}" && cd "${1:-../teleling-deb}" && pwd)
fail() { echo "build.sh: $*" >&2; exit 1; }

[ -z "$(git status --porcelain --untracked-files=no)" ] \
	|| echo "build.sh: uncommitted changes are left out, building HEAD" >&2
up=$(git show HEAD:CMakeLists.txt | sed -n 's/^project(teleling VERSION \([0-9.]*\).*/\1/p' | head -1)
[ -n "$up" ] || fail "no project(teleling VERSION ...) in CMakeLists.txt"
stamp=$(TZ=UTC git log -1 --date=format-local:%Y%m%d.%H%M%S --format=%cd HEAD)
rev=$(git rev-parse --short=7 HEAD)
V=$up+git$stamp.g$rev
TUXLING=${TUXLING:-ON}
case $TUXLING in
ON) ;;
OFF) V=$V~generic ;;
*) fail "TUXLING is ON or OFF" ;;
esac
echo "teleling $V for $ARCH"
[ -n "${TELELING_API_ID:-}" ] && [ -n "${TELELING_API_HASH:-}" ] \
	|| echo "build.sh: no TELELING_API_ID/TELELING_API_HASH, the package runs only its demo mode" >&2

W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
# The same source path in every build, so that the compiler cache hits (absolute paths are part of its keys).
S=$W/teleling
mkdir -p "$S"
git archive HEAD | tar -x -C "$S"
[ ! -e "$S/vendor" ] && [ ! -e "$S/.cargo" ] || fail "vendor/ or .cargo/ is part of the repository"
cp debian/tuxling-registry.asc "$W/tuxling-registry.asc"

# This build's changelog entry, dated by the commit
branch=$(git rev-parse --abbrev-ref HEAD)
{
	printf 'teleling (%s) %s; urgency=medium\n\n' "$V" "$SUITE"
	printf '  * Build of %s at %s.\n\n' "$branch" "$(git rev-parse HEAD)"
	printf ' -- %s  %s\n\n' "$(sed -n 's/^Maintainer: //p' debian/control)" "$(git log -1 --format=%cD HEAD)"
	cat debian/changelog
} > "$S/debian/changelog"

CH=$W/cargo-home
if [ -n "${TELELING_CARGO_HOME:-}" ]; then
	mkdir -p "$TELELING_CARGO_HOME"
	CH=$(cd "$TELELING_CARGO_HOME" && pwd)
fi

cat > "$W/inner.sh" <<'EOF'
set -eu
trap 'chown -R "$HUID:$HGID" /out /b /cargo /sccache' EXIT
export DEBIAN_FRONTEND=noninteractive LC_ALL=C.UTF-8
log() { echo "== $*"; }
apt() { apt-get "$@" >> /b/apt.log 2>&1 || { tail -40 /b/apt.log; exit 1; }; }

tuxling_sources() {
	log "package sources: Debian $SUITE, Mobian, tuxling (pin 1001 for what it builds here)"
	apt install -y --no-install-recommends ca-certificates mobian-archive-keyring
	[ -f /etc/apt/sources.list.d/mobian.sources ] || { echo "mobian-archive-keyring brought no mobian.sources"; exit 1; }
	install -m 644 /b/tuxling-registry.asc /usr/share/keyrings/tuxling-registry.asc
	printf '%s\n' 'Types: deb' 'URIs: https://codeberg.org/api/packages/tuxling/debian' 'Suites: testing' \
		'Components: main' 'Signed-By: /usr/share/keyrings/tuxling-registry.asc' > /etc/apt/sources.list.d/tuxling.sources
	apt update
	ls /var/lib/apt/lists/codeberg.org_api_packages_tuxling_*_Packages* > /dev/null 2>&1 || { echo "tuxling not reachable"; exit 1; }
	ls /var/lib/apt/lists/repo.mobian.org_*_Packages* > /dev/null 2>&1 || { echo "Mobian not reachable"; exit 1; }
	# tuxling builds for the phone (arm64), but its packages of architecture all are offered everywhere: on another
	# architecture they could need libraries tuxling does not build there (libkirigami-data without its libkirigami6).
	# Its versions win for what it builds for this architecture and for architecture-independent packages of sources
	# that have no binaries for it in Debian or Mobian; the rest of tuxling only where nothing else has the package.
	A=$(dpkg --print-architecture)
	lists() { for f in /var/lib/apt/lists/*_binary-"$1"_Packages*; do
		case $f in *codeberg.org_api_packages_tuxling_*) [ "$2" = tuxling ] && echo "$f" ;; *) [ "$2" = other ] && echo "$f" ;; esac
	done; }
	sources() { for f in "$@"; do /usr/lib/apt/apt-helper cat-file "$f"; done \
		| awk '/^Package:/ {p = $2; s = $2} /^Source:/ {s = $2} /^$/ {if (p) print p, s; p = ""} END {if (p) print p, s}'; }
	sources $(lists "$A" tuxling) > /tmp/tuxling-arch
	sources $(lists all tuxling) > /tmp/tuxling-all
	sources $(lists "$A" other) | cut -d' ' -f2 | sort -u > /tmp/other-sources
	pin=$({ cut -d' ' -f1 /tmp/tuxling-arch
		cut -d' ' -f2 /tmp/tuxling-arch | sort -u > /tmp/tuxling-sources
		while read -r p s; do
			grep -qxF "$s" /tmp/tuxling-sources || ! grep -qxF "$s" /tmp/other-sources || continue
			echo "$p"
		done < /tmp/tuxling-all; } | sort -u | tr '\n' ' ')
	{
		[ -z "$pin" ] || printf '%s\n' "Package: $pin" 'Pin: origin codeberg.org' 'Pin-Priority: 1001' ''
		printf '%s\n' 'Package: *' 'Pin: origin codeberg.org' 'Pin-Priority: 100'
	} > /etc/apt/preferences.d/tuxling
	echo "tuxling first for $(echo $pin | wc -w) packages"
}
apt update
if [ "$TUXLING" = ON ]; then
	tuxling_sources
else
	log "package sources: Debian $SUITE"
fi
apt dist-upgrade -y --allow-downgrades --no-install-recommends
apt install -y --no-install-recommends build-essential ca-certificates dpkg-dev fakeroot cargo git curl xz-utils
if [ -n "${SCCACHE_DIR:-}" ]; then
	# CMakeLists.txt turns the cache on when SCCACHE_DIR is set (C++, Rust and the C of crates)
	apt install -y --no-install-recommends sccache
	export SCCACHE_CACHE_SIZE=${SCCACHE_CACHE_SIZE:-3G}
	log "compiler cache: $(du -sh /sccache | cut -f1) in /sccache, limit $SCCACHE_CACHE_SIZE"
fi

log "vendoring crates"
cd /b/teleling
export CARGO_HOME=/cargo CARGO_TERM_COLOR=never
CXX=$(awk '/^\[\[package\]\]/ {n = ""} /^name = / {n = $3}
	/^version = / && n == "\"cxx\"" {gsub(/"/, "", $3); print $3; exit}' core/Cargo.lock)
[ -n "$CXX" ] || { echo "cxx is not in core/Cargo.lock"; exit 1; }
SUM=$(curl -fsS --retry 3 https://index.crates.io/cx/xb/cxxbridge-cmd | grep -F "\"vers\":\"$CXX\"" \
	| sed -n 's/.*"cksum":"\([0-9a-f]\{64\}\)".*/\1/p')
[ -n "$SUM" ] || { echo "cxxbridge-cmd $CXX is not in the crates.io index"; exit 1; }
mkdir -p /tmp/cxxbridge
curl -fsS --retry 3 -o /tmp/cxxbridge.crate "https://static.crates.io/crates/cxxbridge-cmd/cxxbridge-cmd-$CXX.crate"
echo "$SUM  /tmp/cxxbridge.crate" | sha256sum -c --status || { echo "cxxbridge-cmd $CXX does not match the index"; exit 1; }
tar -xzf /tmp/cxxbridge.crate -C /tmp/cxxbridge --no-same-owner
K=/tmp/cxxbridge/cxxbridge-cmd-$CXX
[ -f "$K/Cargo.lock" ] || { echo "cxxbridge-cmd $CXX has no Cargo.lock"; exit 1; }
cargo vendor --locked --manifest-path core/Cargo.toml --sync "$K/Cargo.toml" vendor \
	> /tmp/vendor.toml 2> /b/vendor.log || { tail -40 /b/vendor.log; exit 1; }
grep -q '^\[source.vendored-sources\]' /tmp/vendor.toml || { echo "cargo vendor wrote no configuration"; exit 1; }
# cxxbridge-cmd itself is not vendored (only its dependencies): add it as a registry crate
Z=vendor/cxxbridge-cmd
[ ! -e "$Z" ] || Z=vendor/cxxbridge-cmd-$CXX
[ ! -e "$Z" ] || { echo "$Z exists already"; exit 1; }
cp -a "$K" "$Z"
printf '{"files":{},"package":"%s"}\n' "$SUM" > "$Z/.cargo-checksum.json"
mkdir .cargo
{
	echo "# Written by debian/build.sh: every crate comes from vendor/, so the build needs no network."
	echo "# Also covers \"cargo install cxxbridge-cmd --version $CXX --locked\" run by corrosion_add_cxxbridge."
	echo
	cat /tmp/vendor.toml
} > .cargo/config.toml
echo "$(find vendor -mindepth 1 -maxdepth 1 -type d | wc -l) crates in vendor/ ($(du -sm vendor | cut -f1) MB)"
# keep only what a later vendoring needs again: downloaded crates
rm -rf /cargo/registry/src
unset CARGO_HOME

log "build dependencies"
OPTIONS="noautodbgsym parallel=${PARALLEL:-$(nproc)}"
PROFILES=
[ -z "${NOCHECK:-}" ] || { OPTIONS="$OPTIONS nocheck"; PROFILES=nocheck; }
[ "$TUXLING" = ON ] || PROFILES="$PROFILES pkg.teleling.notuxling"
export DEB_BUILD_OPTIONS="$OPTIONS" DEB_BUILD_PROFILES="$PROFILES"
if ls /debs/*.deb > /dev/null 2>&1; then apt install -y --no-install-recommends /debs/*.deb; fi
apt build-dep -y --arch-only --no-install-recommends ./
[ "$TUXLING" = OFF ] || for b in $(/usr/lib/apt/apt-helper cat-file /var/lib/apt/lists/codeberg.org_api_packages_tuxling_*_Packages* \
		| sed -n 's/^Package: //p' | sort -u); do
	dpkg-query -W -f '${db:Status-Abbrev} ${Package} ${Version}\n' "$b" 2> /dev/null | awk '$1 == "ii" {print "  from tuxling:", $2, $3}'
done

log "dpkg-buildpackage"
t0=$(date +%s)
built=0
dpkg-buildpackage --build=source,any -us -uc > /b/build.log 2>&1 || built=$?
# The log becomes public: neither value of the Telegram API may be in it.
for v in "${TELELING_API_ID:-}" "${TELELING_API_HASH:-}"; do
	[ -z "$v" ] || ! printf '%s\n' "$v" | grep -qwFf - /b/build.log || {
		rm /b/build.log; echo "the credentials for the Telegram API are in the build log, log removed"; exit 1; }
done
[ $built = 0 ] || {
	tail -100 /b/build.log; gzip -9n < /b/build.log > /out/build-failed.log.gz; echo "whole log: build-failed.log.gz"; exit 1; }
echo "built in $(( ($(date +%s) - t0) / 60 )) min"
grep -E '^[0-9]+% tests passed|\*\*\*(Skipped|Failed)' /b/build.log || [ -n "${NOCHECK:-}" ] || { echo "no tests ran"; exit 1; }
if grep -q '\*\*\*Skipped' /b/build.log; then echo "tests were skipped"; exit 1; fi
if [ -n "${SCCACHE_DIR:-}" ]; then
	sccache --show-stats | grep -E '^(Compile requests|Cache hits|Cache misses|Non-cacheable calls|Cache size)' || true
	sccache --stop-server > /dev/null 2>&1 || true
fi
if grep -E '^ +(Updating (crates\.io|git)|Downloading crates|Downloaded )' /b/build.log; then
	echo "cargo used the network during the build"; exit 1
fi

log "install and start"
cd /b
DEB=teleling_${V}_$(dpkg --print-architecture).deb
apt install -y --no-install-recommends "./$DEB"
if ldd /usr/bin/teleling | grep 'not found'; then echo "unresolved libraries"; exit 1; fi
mkdir -p /tmp/rt && chmod 700 /tmp/rt
QT_QPA_PLATFORM=offscreen XDG_RUNTIME_DIR=/tmp/rt teleling --version
QT_QPA_PLATFORM=offscreen XDG_RUNTIME_DIR=/tmp/rt teleling --help > /tmp/help.txt 2>&1 || { cat /tmp/help.txt; exit 1; }
grep -q -- '--demo' /tmp/help.txt || { cat /tmp/help.txt; echo "teleling --help without the options"; exit 1; }

cp teleling_$V*.deb teleling_$V.dsc teleling_$V.tar.* teleling_$V*.buildinfo /out/
gzip -9n < build.log > /out/teleling_${V}_build.log.gz
EOF

mkdir -p "$CH"
SC=$W/sccache
CACHE_OPTS=()
if [ -n "${TELELING_SCCACHE_DIR:-}" ]; then
	mkdir -p "$TELELING_SCCACHE_DIR"
	SC=$(cd "$TELELING_SCCACHE_DIR" && pwd)
	CACHE_OPTS=(-e SCCACHE_DIR=/sccache -e SCCACHE_CACHE_SIZE="${SCCACHE_CACHE_SIZE:-}")
fi
mkdir -p "$SC"
DEBS_OPTS=()
[ -z "${TELELING_EXTRA_DEBS:-}" ] || DEBS_OPTS=(-v "$(cd "$TELELING_EXTRA_DEBS" && pwd):/debs:ro")
# shellcheck disable=SC2086
docker run --rm ${DOCKER_RUN_OPTS:-} "${DEBS_OPTS[@]}" -e TUXLING="$TUXLING" -e NOCHECK="${NOCHECK:-}" -e TELELING_API_ID -e TELELING_API_HASH --platform "linux/$ARCH" -e V="$V" -e SUITE="$SUITE" -e PARALLEL="${PARALLEL:-}" -e HUID="$(id -u)" -e HGID="$(id -g)" \
	"${CACHE_OPTS[@]}" -v "$W:/b" -v "$OUT:/out" -v "$CH:/cargo" -v "$SC:/sccache" "$IMAGE" sh /b/inner.sh

cd "$OUT"
deb=teleling_${V}_$ARCH.deb
[ -f "$deb" ] || fail "no $deb"
dpkg-deb -x "$deb" "$W/deb"
for f in usr/bin/teleling usr/share/applications/org.teleling.Teleling.desktop usr/share/dbus-1/services/org.teleling.Teleling.service \
	etc/xdg/autostart/org.teleling.Teleling.desktop usr/share/metainfo/org.teleling.Teleling.metainfo.xml usr/share/knotifications6/teleling.notifyrc \
	usr/share/icons/hicolor/scalable/apps/org.teleling.Teleling.svg \
	usr/share/icons/hicolor/scalable/status/teleling-unread-symbolic.svg usr/share/locale/de/LC_MESSAGES/teleling.mo \
	usr/share/doc/teleling/vendor-licenses.gz; do
	[ -f "$W/deb/$f" ] || fail "$deb: /$f is missing"
done
echo "$deb: $(du -k "$deb" | cut -f1) KiB, Installed-Size $(dpkg-deb -f "$deb" Installed-Size) KiB"
dpkg-deb -f "$deb" Depends
sha256sum -- teleling_"$V"* > SHA256SUMS."$V"
cp SHA256SUMS."$V" SHA256SUMS
echo "version=$V" > VERSION
cat SHA256SUMS
