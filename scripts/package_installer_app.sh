#!/usr/bin/env bash
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$project_root"

build_directory="${PYAPPEXEC_BUILD_DIR:-$project_root/build}"
output_directory="${PYAPPEXEC_DIST_DIR:-$project_root/dist}"
version="$(sed -n 's/.*kAppVersion[^"]*"\([^"]*\)".*/\1/p' include/app_version.hpp)"
architecture="$(uname -m)"
identity="${CODESIGN_IDENTITY:--}"

PYAPPEXEC_BUILD_DIR="$build_directory" scripts/build_macos.sh \
    -DBUILD_LAUNCHER=ON -DBUILD_GUI_LAUNCHER=ON -DBUILD_INSTALLER=ON -DBUILD_TESTING=OFF "$@"

deploy="$(command -v macdeployqt || true)"
if [[ -z "$deploy" ]]; then
    deploy="$(brew --prefix qt)/bin/macdeployqt"
fi
[[ -x "$deploy" ]] || { echo "macdeployqt is required." >&2; exit 1; }

mkdir -p "$output_directory"
staging="$(mktemp -d "$output_directory/.pyappexec-package.XXXXXX")"
trap 'rm -rf -- "$staging"' EXIT

make_bundle() {
    local bundle="$1" executable="$2" display="$3" identifier="$4"
    shift 4
    mkdir -p "$bundle/Contents/MacOS" "$bundle/Contents/Resources"
    cp "$build_directory/$executable" "$bundle/Contents/MacOS/$executable"
    cp resources/icons/macos/PyAppExec.icns "$bundle/Contents/Resources/PyAppExec.icns"
    cat > "$bundle/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>$display</string>
    <key>CFBundleIdentifier</key><string>$identifier</string>
    <key>CFBundleExecutable</key><string>$executable</string>
    <key>CFBundleIconFile</key><string>PyAppExec.icns</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>LSMinimumSystemVersion</key><string>11.0</string>
</dict>
</plist>
PLIST
    plutil -lint "$bundle/Contents/Info.plist"
    "$deploy" "$bundle" -always-overwrite -no-strip "$@"
}

installer="$staging/PyAppExec_Installer.$version.$architecture.app"
launcher="$staging/PyAppExecLauncher.app"
cli_launcher="$staging/PyAppExecCliLauncher.app"
make_bundle "$installer" pyappexec_installer "PyAppExec Installer" net.quicknode.pyappexec.installer
make_bundle "$launcher" pyappexec "PyAppExec" net.quicknode.pyappexec.launcher
make_bundle "$cli_launcher" pyappexec_cli "PyAppExec CLI" net.quicknode.pyappexec.cli -no-plugins

# The installer copies the selected deployed bundle on customers' machines,
# where Homebrew, Qt, and macdeployqt may be unavailable.
mv "$launcher" "$installer/Contents/Resources/PyAppExecLauncher.app"
mv "$cli_launcher" "$installer/Contents/Resources/PyAppExecCliLauncher.app"
/usr/bin/codesign --force --deep --timestamp=none --sign "$identity" "$installer"
/usr/bin/codesign --verify --deep --strict "$installer"

destination="$output_directory/$(basename "$installer")"
backup=""
if [[ -e "$destination" ]]; then
    backup="$output_directory/$(basename "$installer").previous.$(date +%s)"
    mv "$destination" "$backup"
fi
if ! mv "$installer" "$destination"; then
    if [[ -n "$backup" ]]; then mv "$backup" "$destination"; fi
    exit 1
fi
printf 'Installer bundle created at %s\n' "$destination"
if [[ -n "$backup" ]]; then printf 'Previous bundle preserved at %s\n' "$backup"; fi
