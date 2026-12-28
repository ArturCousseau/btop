#!/bin/sh
# Installs or updates the latest release of this fork, see FORK.md.
#
#   curl -fsSL https://raw.githubusercontent.com/ArturCousseau/btop/main/install.sh | sh
#
# Installs to ~/.local, set PREFIX for another location.

set -eu

#? In a function so that nothing is executed if the download of this script is interrupted
main() {
	url="${BTOP_URL:-https://github.com/ArturCousseau/btop/releases/latest/download}"
	prefix="${PREFIX:-$HOME/.local}"

	case "$(uname -s) $(uname -m)" in
		"Linux x86_64") archive=btop-linux-x86_64.tar.gz ;;
		"Darwin arm64") archive=btop-macos-arm64.tar.gz ;;
		*) fail "no prebuilt version for $(uname -s) $(uname -m), compile it from source" ;;
	esac

	tmp=$(mktemp -d)
	trap 'rm -rf "$tmp"' EXIT
	trap 'exit 1' HUP INT TERM

	echo "Downloading $archive"
	curl -fsSL -o "$tmp/$archive" "$url/$archive" || fail "download failed"
	curl -fsSL -o "$tmp/SHA256SUMS" "$url/SHA256SUMS" || fail "download failed"

	expected=$(awk -v name="$archive" '$2 == name { print $1 }' "$tmp/SHA256SUMS")
	if command -v sha256sum >/dev/null; then
		actual=$(sha256sum "$tmp/$archive")
	else
		actual=$(shasum -a 256 "$tmp/$archive")
	fi
	[ -n "$expected" ] && [ "${actual%% *}" = "$expected" ] || fail "checksum mismatch"

	mkdir "$tmp/files"
	tar -xzf "$tmp/$archive" -C "$tmp/files"
	"$tmp/files/bin/btop" --version >/dev/null || fail "the prebuilt version doesn't work on this system, compile it from source"

	#? Remove first, a running binary can't be overwritten
	mkdir -p "$prefix/bin" "$prefix/share"
	rm -f "$prefix/bin/btop"
	cp "$tmp/files/bin/btop" "$prefix/bin/btop"
	cp -R "$tmp/files/share/." "$prefix/share/"
	#? Launchers often don't have $prefix/bin in PATH and would open another btop
	desktop=share/applications/btop.desktop
	sed "s|^Exec=.*|Exec=\"$prefix/bin/btop\"|" "$tmp/files/$desktop" > "$prefix/$desktop"
	echo "Installed to $prefix/bin/btop"

	current=$(command -v btop || true)
	if [ "$current" != "$prefix/bin/btop" ]; then
		echo "Note: 'btop' runs ${current:-nothing}, put $prefix/bin first in PATH to use this version"
	else
		echo "Terminals that are already open may still run another btop, open a new one or run 'hash -r'"
	fi
}

fail() {
	echo "Error: $1" >&2
	exit 1
}

main
