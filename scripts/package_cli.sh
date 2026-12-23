#!/usr/bin/env bash
# Builds the release CLI and packs it, with its licenses, into
# dist/covarray-VERSION-PLATFORM.tar.gz (.zip on Windows).
#
#   scripts/package_cli.sh PLATFORM [CMAKE_ARGS...]
#
# Used by .github/workflows/release.yml; PLATFORM is only a label.
set -euo pipefail

platform=$1
shift
cd "$(dirname "$0")/.."

cmake --preset release -DCOVARRAY_BUILD_TESTS=OFF "$@"
cmake --build --preset release --target covarray_cli

exe=build/release/apps/cli/covarray
[[ -f $exe.exe ]] && exe=$exe.exe
version=$("$exe" --version | tr -d '\r' | awk '{print $NF}')
name=covarray-$version-$platform

rm -rf "dist/$name"
mkdir -p "dist/$name"
cp "$exe" LICENSE README.md CHANGELOG.md "dist/$name/"
# nlohmann/json is compiled into the CLI, and its license asks for the
# notice to go along.
cp build/release/vcpkg_installed/*/share/nlohmann-json/copyright \
    "dist/$name/LICENSE-nlohmann-json.txt"

cd dist
if [[ $exe == *.exe ]]; then
    7z a -bso0 "$name.zip" "$name"
else
    tar -czf "$name.tar.gz" "$name"
fi
rm -rf "$name"
ls -l
