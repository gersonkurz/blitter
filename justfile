# Cross-platform build automation for Blitter (macOS: Xcode/Swift, Windows: MSBuild/C++20/WinUI 3)
# macOS requires: just, xcodegen, xcbeautify, swiftformat, swiftlint
# Windows requires: just, VS 18 Developer Command Prompt (cmd.exe + msbuild)

set shell := ["bash", "-euo", "pipefail", "-c"]
set windows-shell := ["cmd.exe", "/c"]

project := "Blitter.xcodeproj"
scheme := "Blitter"
derived_data := "build/DerivedData"
destination := "platform=macOS,arch=arm64"
win_sln := "windows\\Blitter.sln"
win_bin := "windows\\build\\bin\\x64"

# Shared version from VERSION (single source of truth for macOS & Windows)
version := trim(read("VERSION"))

# Show the available recipes
default:
    @just --list

# Generate Blitter.xcodeproj from project.yml
[macos]
generate:
    xcodegen generate --quiet

# Render the app icon (docs/logo/*.svg) into Sources/BlitterApp/AppIcon.icns
[macos]
icon:
    #!/usr/bin/env bash
    set -euo pipefail
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    swiftc -O tools/render-icon.swift -o "$work/render-icon"
    "$work/render-icon" docs/logo/blitter-chip.svg docs/logo/blitter-chip-small.svg "$work/AppIcon.iconset"
    iconutil -c icns "$work/AppIcon.iconset" -o Sources/BlitterApp/AppIcon.icns

# Build the app (Debug or Release): `just build Release`. Arguments are positional, so
# `just build config=Release` would pass "config=Release" — refused here with a clear message
# instead of a misleading package-resolution error from xcodebuild.
[macos]
build config="Debug": generate
    @config={{quote(config)}}; case "$config" in Debug|Release) ;; *) printf 'error: unknown configuration "%s" — use: just build Debug | just build Release\n' "$config" >&2; exit 2;; esac
    xcodebuild build -project {{project}} -scheme {{scheme}} -configuration {{quote(config)}} \
        -destination "{{destination}}" -derivedDataPath {{derived_data}} | xcbeautify --quiet

# Build the Windows solution (Debug or Release): `just build Release`
[windows]
build config="Debug":
    @if /I not "{{config}}"=="Debug" if /I not "{{config}}"=="Release" (echo error: unknown configuration "{{config}}" - use: just build Debug ^| just build Release >&2 & exit /b 2)
    msbuild {{win_sln}} /t:Restore /p:RestoreSources="%USERPROFILE%\.nuget\packages" /nologo /v:minimal
    msbuild {{win_sln}} /t:Build /p:Configuration={{config}} /p:Platform=x64 /m /nologo /v:minimal

# Slow and uneven inside a full test run, so it runs on its own; .blitterprobe is a kind no real file has.
# Check that Open With's Always Open really changes a kind's default app (on .blitterprobe)
[macos]
launch-services: generate
    TEST_RUNNER_BLITTER_LAUNCH_SERVICES=1 xcodebuild test -project {{project}} -scheme {{scheme}} \
        -configuration Debug -destination "{{destination}}" -derivedDataPath {{derived_data}} \
        -only-testing:BlitterAppTests/OpenWithMenuTests | xcbeautify --quiet

# Make the manual's screenshots from the app (docs/manual/images); see CLAUDE.md, Manual.
# In English (US), whatever this Mac's language: sizes read "3.3 MB" as the manual does.
[macos]
screenshots: generate
    TEST_RUNNER_BLITTER_SCREENSHOTS=1 xcodebuild test -project {{project}} -scheme {{scheme}} -configuration Debug \
        -destination "{{destination}}" -derivedDataPath {{derived_data}} \
        -testLanguage en -testRegion US -only-testing:BlitterAppTests/ManualScreenshots | xcbeautify --quiet

# The manual's pictures of open menus (#69): the real app, isolated (BLITTER_PROFILE), on demo
# folders, driven over its automation socket. Needs Screen Recording for this terminal, and the
# Mac to itself for its half a minute: menus open only in the active app.
[macos]
menu-screenshots: (build "Debug")
    #!/usr/bin/env bash
    set -euo pipefail
    app="{{derived_data}}/Build/Products/Debug/Blitter.app"
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    swiftc -O tools/menu-window.swift -o "$work/menu-window"
    set +e
    "$work/menu-window" --check 2>"$work/check" # 2: no Screen Recording permission
    check=$?
    set -e
    if [ "$check" -eq 2 ]; then cat "$work/check" >&2; exit 2; fi
    # Made by this run, or not at all: a folder of that name that is already there is left alone.
    demo="/Users/Shared/Blitter Demo"
    if ! mkdir "$demo" 2>/dev/null; then echo "$demo is already there; remove it first." >&2; exit 1; fi
    trap 'rm -rf "$work" "$demo"' EXIT
    stamp() { touch -t "$1" "$2"; }
    file() { mkdir -p "$(dirname "$demo/$1")"; mkfile -n "$2" "$demo/$1"; stamp "$3" "$demo/$1"; }
    file "Projects/blitter/README.md" 4812 202610281412
    file "Projects/blitter/justfile" 3406 202610271412
    file "Projects/blitter/project.yml" 2210 202610211412
    file "Projects/blitter/LICENSE" 1067 202610021412
    file "Projects/blitter/Sources/App.swift" 2048 202610300912
    file "Projects/blitter/Tests/AppTests.swift" 1024 202610300912
    file "Projects/blitter/docs/manual.md" 1024 202610280912
    for number in 1 2 3 4 5 6; do
        file "Pictures/Iceland 2026/IMG_$((4100 + number * 7)).jpg" $((3100000 + number * 211337)) 2026100$((3 + number))1412
    done
    # The folders' own dates, set after their files were made (which changed them).
    stamp 202610300912 "$demo/Projects/blitter/Sources"
    stamp 202610300912 "$demo/Projects/blitter/Tests"
    stamp 202610280912 "$demo/Projects/blitter/docs"
    profile="$demo/.profile"
    mkdir -m 700 "$profile"
    printf '[favorites]\nfolders = ["%s/Projects", "%s/Pictures", "/Applications"]\n' "$demo" "$demo" > "$profile/settings.toml"
    BLITTER_PROFILE="$profile" "$app/Contents/MacOS/Blitter" >/dev/null 2>&1 &
    pid=$!
    # Never another Blitter; waited for, so bash does not report it "Terminated" (#86).
    trap 'kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true; rm -rf "$work" "$demo"' EXIT
    export BLITTER_SOCKET="$profile/automation.sock"
    cli="$app/Contents/Helpers/blitter"
    for _ in $(seq 50); do "$cli" state >/dev/null 2>&1 && break; sleep 0.2; done
    "$cli" navigate left "$demo/Projects/blitter" >/dev/null
    "$cli" navigate right "$demo/Pictures/Iceland 2026" >/dev/null
    "$cli" activate left >/dev/null
    # A menu can fail to open (#86): Blitter must be the active app, and an app you are using
    # meanwhile keeps it from becoming one. So each menu is asked for up to three times.
    shoot() { # name, params
        for _ in 1 2 3; do
            "$cli" call showMenu "$2" >/dev/null
            sleep 1.5
            if bounds=$("$work/menu-window" "$pid" 2>/dev/null); then
                screencapture -x -R "$bounds" "docs/manual/images/$1.png"
                sleep 3 # until it closed
                return 0
            fi
            sleep 3 # one that opened late has closed again
        done
        echo "error: no picture of $1: its menu did not open (three tries; leave the Mac alone while it runs)" >&2
        exit 1
    }
    "$cli" select left README.md >/dev/null
    shoot menu-items '{"menu": "context", "side": "left", "seconds": 4}'
    "$cli" select left >/dev/null # nothing selected: the folder's menu
    shoot menu-folder '{"menu": "context", "side": "left", "seconds": 4}'
    # Not Go: macOS shows ⌘[ and ⌘] as the keyboard layout types them (⌘Ö, ⌘Ä on a German one).
    for menu in File Edit; do
        shoot "menu-$(echo "$menu" | tr '[:upper:]' '[:lower:]')" "{\"menu\": \"$menu\", \"seconds\": 4}"
    done
    echo "Pictures of open menus in docs/manual/images (menu-*.png)."

# Write the manual's generated reference pages (docs/manual/reference) from the code
[macos]
manual: generate
    TEST_RUNNER_BLITTER_WRITE_MANUAL=1 xcodebuild test -project {{project}} -scheme {{scheme}} -configuration Debug \
        -destination "{{destination}}" -derivedDataPath {{derived_data}} \
        -only-testing:BlitterModelTests/ManualReferenceTests | xcbeautify --quiet

# Build and launch the Debug app
[macos]
run: (build "Debug")
    open "{{derived_data}}/Build/Products/Debug/Blitter.app"

# Build and launch BlitterApp.exe (Debug or Release)
[windows]
run config="Debug": (build config)
    start "" "{{win_bin}}\{{config}}\BlitterApp\BlitterApp.exe"

# Run all unit tests. xcodebuild always executes them; there is no test result cache.
# Where `just test` puts a run's result bundle and log (a failed run's are kept in failed-runs/).
test_output := "build"

[macos]
test: generate
    #!/usr/bin/env bash
    # A failed run keeps its result bundle and full log in build/failed-runs (#120): a test that
    # fails once can be looked into afterwards. A passing run keeps nothing.
    set -uo pipefail
    out={{quote(test_output)}}
    runs="$out/failed-runs"
    stamp=$(date +%Y%m%d-%H%M%S)
    bundle="$out/test-run-$stamp.xcresult"
    log="$out/test-run-$stamp.log"
    mkdir -p "$out" # before the log is opened: after `just clean` or in a fresh checkout too
    rm -rf "$bundle"
    xcodebuild test -project {{project}} -scheme {{scheme}} -configuration Debug \
        -destination "{{destination}}" -derivedDataPath {{derived_data}} -resultBundlePath "$bundle" 2>&1 \
        | tee "$log" | xcbeautify
    status=${PIPESTATUS[0]}
    if [ "$status" -eq 0 ]; then
        rm -rf "$bundle" "$log"
    else
        mkdir -p "$runs"
        mv "$bundle" "$log" "$runs/" 2>/dev/null
        echo "The failed run is kept: $runs/$(basename "$bundle") and $runs/$(basename "$log")" >&2
    fi
    exit "$status"

# Build and run Windows C++ unit tests & spec conformance fixtures
[windows]
test config="Debug": (build config)
    "{{win_bin}}\{{config}}\BlitterTests\BlitterTests.exe"

# Check formatting, lint rules and module boundaries without changing anything
[macos]
lint: check-boundaries
    swiftformat --lint .
    swiftlint lint --strict --quiet

# BlitterCore, BlitterModel and BlitterGit must not depend on UI frameworks; Core and Model
# not on BlitterGit either
[macos]
check-boundaries:
    #!/usr/bin/env bash
    set -euo pipefail
    # Covers attributes (@testable, @preconcurrency), access levels (public import), kind imports
    # (import class AppKit.NSView), submodules and several imports on one line separated by ';'.
    pattern='(^|;)\s*((@[A-Za-z_]+(\([^)]*\))?|open|public|package|internal|fileprivate|private)\s+)*import\s+((typealias|struct|class|enum|protocol|let|var|func)\s+)?(AppKit|Cocoa|SwiftUI)\b'
    if grep -rnE "$pattern" Sources/BlitterCore Sources/BlitterModel Sources/BlitterGit; then
        echo "error: BlitterCore, BlitterModel and BlitterGit must not import AppKit, Cocoa or SwiftUI" >&2
        exit 1
    fi
    git_pattern="${pattern/(AppKit|Cocoa|SwiftUI)/BlitterGit}"
    if grep -rnE "$git_pattern" Sources/BlitterCore Sources/BlitterModel; then
        echo "error: BlitterCore and BlitterModel must not import BlitterGit" >&2
        exit 1
    fi
    echo "Module boundaries OK"

# BlitterCore, BlitterModel and BlitterGit must not include WinUI/XAML headers; Core/Model not BlitterGit
[windows]
check-boundaries:
    @findstr /S /I /N /C:"winrt/Microsoft.UI" /C:"winrt/Windows.UI.Xaml" /C:"microsoft.ui.xaml" /C:"App.xaml" /C:"MainWindow.xaml" windows\BlitterCore\*.* windows\BlitterModel\*.* windows\BlitterGit\*.* >nul 2>&1 && (echo error: BlitterCore, BlitterModel and BlitterGit must not include WinUI/XAML headers >&2 & exit /b 1) || ver >nul
    @findstr /S /I /N /C:"blitter/git/" windows\BlitterCore\*.* windows\BlitterModel\*.* >nul 2>&1 && (echo error: BlitterCore and BlitterModel must not depend on BlitterGit >&2 & exit /b 1) || ver >nul
    @echo Windows module boundaries OK

# Format all sources in place
[macos]
format:
    swiftformat .

# Everything that must pass before review: generate, lint, build and test
[macos]
verify: generate lint test

# Everything that must pass before review on Windows: boundaries, build and unit tests
[windows]
verify config="Debug": check-boundaries (test config)

# Stage Release|x64 payload and build the standalone Windows MSI via MSIS (into releases\ & windows\setup\)
[windows]
package: (build "Release")
    @if exist windows\build\stage\x64 rmdir /s /q windows\build\stage\x64
    @if exist windows\build\symbols\x64 rmdir /s /q windows\build\symbols\x64
    @mkdir windows\build\stage\x64
    @mkdir windows\build\symbols\x64
    @robocopy {{win_bin}}\Release\BlitterApp windows\build\stage\x64 /E /XF *.pdb *.exp *.lib *.ilk *.winmd >nul & if errorlevel 8 exit /b 1
    @copy /Y {{win_bin}}\Release\BlitterCli\blitter.exe windows\build\stage\x64\ >nul
    @copy /Y {{win_bin}}\Release\BlitterApp\*.pdb windows\build\symbols\x64\ >nul
    @copy /Y {{win_bin}}\Release\BlitterCli\*.pdb windows\build\symbols\x64\ >nul
    @cd windows\setup && msis /BUILD /STANDALONE blitter-x64.msis
    @if not exist releases mkdir releases
    @copy /Y windows\setup\blitter-{{version}}-x64.msi releases\ >nul
    @echo Created releases\blitter-{{version}}-x64.msi

# Verify the built Windows MSI without installing it (msiexec /a extract + SHA-256 check)
[windows]
check-msi:
    @powershell -NoProfile -ExecutionPolicy Bypass -File windows\scripts\check-msi.ps1

# Build a Developer ID signed Release app and wrap it in a signed DMG under releases/.
# Signs with $MACOS_CODESIGN_IDENTITY (default: the Developer ID Application certificate).
# Everything is staged in build/ first; existing artifacts in releases/ are only touched on success.
[macos]
package: generate
    #!/usr/bin/env bash
    set -euo pipefail
    stage=build/package
    rm -rf "$stage"
    mkdir -p "$stage"
    identity="${MACOS_CODESIGN_IDENTITY:-Developer ID Application}"
    xcodebuild build -project {{project}} -scheme {{scheme}} -configuration Release \
        -destination "{{destination}}" -derivedDataPath {{derived_data}} CODE_SIGN_IDENTITY="$identity" \
        | xcbeautify --quiet
    app="{{derived_data}}/Build/Products/Release/Blitter.app"
    codesign --verify --strict --deep "$app"
    name="Blitter-{{version}}.dmg"
    tools/make-dmg.sh "$app" "{{version}}" "$stage/$name"
    mkdir -p releases
    mv -f "$stage/$name" "releases/$name"
    (cd releases && shasum -a 256 "$name" > checksums.txt)
    echo "Created releases/$name"

# Needs Apple notary credentials, stored once:
# xcrun notarytool store-credentials blitter-notary --apple-id <you> --team-id 9T5S26964D
# First the app is notarized and stapled, so a copy in /Applications opens without asking Apple
# (offline too); then the DMG, made again around it, in turn. Each must come back Accepted.
# Notarize and staple the packaged release (#99): the app, then the DMG around it.
[macos]
notarize profile="blitter-notary":
    #!/usr/bin/env bash
    set -euo pipefail
    dmg="releases/Blitter-{{version}}.dmg"
    stage=build/notarize
    rm -rf "$stage"
    mkdir -p "$stage"
    submit() { # file: notarized, or stop with the submission's id for its log
        result=$(xcrun notarytool submit "$1" --keychain-profile "{{profile}}" --wait --output-format json)
        if ! grep -Eq '"status" *: *"Accepted"' <<<"$result"; then
            echo "error: $1 was not accepted: $result" >&2
            echo "Why: xcrun notarytool log <id> --keychain-profile {{profile}}" >&2
            exit 1
        fi
        echo "Accepted: $1"
    }
    mount=$(mktemp -d)
    hdiutil attach -nobrowse -readonly -mountpoint "$mount" "$dmg" -quiet
    ditto "$mount/Blitter.app" "$stage/Blitter.app"
    hdiutil detach "$mount" -quiet
    rmdir "$mount"
    ditto -c -k --keepParent "$stage/Blitter.app" "$stage/Blitter.zip"
    submit "$stage/Blitter.zip"
    xcrun stapler staple "$stage/Blitter.app"
    tools/make-dmg.sh "$stage/Blitter.app" "{{version}}" "$stage/Blitter-{{version}}.dmg"
    submit "$stage/Blitter-{{version}}.dmg"
    xcrun stapler staple "$stage/Blitter-{{version}}.dmg"
    spctl --assess --type open --context context:primary-signature -v "$stage/Blitter-{{version}}.dmg"
    # What users get: the app as it comes out of the final DMG, with its own ticket.
    mount=$(mktemp -d)
    hdiutil attach -nobrowse -readonly -mountpoint "$mount" "$stage/Blitter-{{version}}.dmg" -quiet
    status=0
    xcrun stapler validate "$mount/Blitter.app" && spctl --assess --type execute -v "$mount/Blitter.app" || status=$?
    hdiutil detach "$mount" -quiet
    rmdir "$mount"
    if [ "$status" -ne 0 ]; then echo "error: the app in the DMG has no valid ticket" >&2; exit 1; fi
    mv -f "$stage/Blitter-{{version}}.dmg" "$dmg"
    (cd releases && shasum -a 256 "Blitter-{{version}}.dmg" > checksums.txt)

# Remove build output and the generated project
[macos]
clean:
    rm -rf build releases {{project}}

# Remove Windows build outputs
[windows]
clean:
    @if exist windows\build rmdir /s /q windows\build

# Show build information
[macos]
info:
    @echo "Blitter {{version}}"
    @echo "Xcode: $(xcodebuild -version | head -1)"
    @echo "Swift: $(swift --version 2>&1 | head -1)"

# Show Windows build information
[windows]
info:
    @echo Blitter {{version}} (Windows)
    @msbuild -version -nologo

# Run the timing probes (large temporary folders; takes a while)
[macos]
bench: generate
    TEST_RUNNER_BLITTER_BENCHMARK=1 xcodebuild test -project {{project}} -scheme {{scheme}} -configuration Release ENABLE_TESTABILITY=YES \
        -destination "{{destination}}" -derivedDataPath {{derived_data}} \
        -only-testing:BlitterCoreTests/DirectoryListingBenchmark -only-testing:BlitterModelTests/ListingBenchmark | grep -E "BENCHMARK|passed|failed|error"
