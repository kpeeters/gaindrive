#!/bin/bash
# Makes a Debian source package of the desktop player for one Ubuntu
# series, ready for `dput ppa:kasper-peeters/gaindrive`.
#
#   linux/make-source-package.sh SERIES [PPA_REVISION] [OUTDIR]
#
#   SERIES        noble, resolute, ...
#   PPA_REVISION  bump to re-upload the same upstream version (default 1)
#   OUTDIR        default build-ppa
#
# GD_REF picks the commit to package (default HEAD). GPG_KEY, or else
# the DEBSIGN_KEYID that debsign uses, signs the upload; without either
# the package is left unsigned, which is what a local test build wants.
#
# The upstream tarball holds only what the player is built from, and is
# made with `git archive` and single-threaded xz, so the same files give
# the same bytes. That matters: every series is uploaded with the same
# orig tarball, and Launchpad rejects a second, different file with a
# name it has already seen.
set -euo pipefail

series=${1:?usage: $0 SERIES [PPA_REVISION] [OUTDIR]}
rev=${2:-1}
out=${3:-build-ppa}
ref=${GD_REF:-HEAD}

root=$(git rev-parse --show-toplevel)
src=gaindrive-player
up=$(git -C "$root" show "$ref:VERSION" | sed -n 's/^version=//p')
ver="$up-1~ppa${rev}~${series}1"

mkdir -p "$out"
out=$(realpath "$out")
orig="$out/${src}_${up}.orig.tar.xz"

# Archive the tree, not the commit: archiving a commit writes its id into
# the tar header, so the same version packaged from two commits would give
# two different tarballs. The file times are those of the commit that last
# changed VERSION, so they too stay put for one upstream version. (This
# needs the full history, not a shallow clone.)
stamp=$(git -C "$root" log -1 --format=%ct "$ref" -- VERSION)
if [ ! -f "$orig" ]; then
	git -C "$root" archive --format=tar --prefix="$src-$up/" \
		--mtime="@$stamp" "$ref^{tree}" \
		linux src third_party graphics/gaindrive.svg \
		VERSION LICENSE README.md THIRD-PARTY-LICENSES.md \
		':(exclude)linux/debian' \
		':(exclude)linux/make-source-package.sh' \
		| xz -T1 -9 > "$orig"
fi

work="$out/$series"
rm -rf "$work"
mkdir -p "$work"
tar xf "$orig" -C "$work"
ln -s "$orig" "$work/"
tree="$work/$src-$up"
git -C "$root" archive --format=tar "$ref" linux/debian \
	| tar x -C "$tree" --strip-components=1

# The changelog is written here rather than kept in the tree: a PPA
# upload needs the series in it, and one entry per upload is all
# Launchpad looks at. Its date becomes SOURCE_DATE_EPOCH, which is
# what the AppStream release date is taken from, so use the commit's.
when=$(git -C "$root" log -1 --format=%ct "$ref")
cat > "$tree/debian/changelog" <<EOF
$src ($ver) $series; urgency=medium

  * Release $up.

 -- ${DEBFULLNAME:-Kasper Peeters} <${DEBEMAIL:-kasper.peeters@phi-sci.com}>  $(date -R -u -d "@$when")
EOF

key=${GPG_KEY:-${DEBSIGN_KEYID:-}}
if [ -n "$key" ]; then
	sign=(-k"$key")
else
	sign=(-us -uc)
fi
# -d: the machine making the source package need not have the build
# dependencies; Launchpad installs them on its builders.
(cd "$tree" && dpkg-buildpackage -S -sa -d "${sign[@]}")

echo "$work/${src}_${ver}_source.changes"
