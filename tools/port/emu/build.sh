#!/bin/sh
# Builds build/port/emu/dsi-run, a headless DSi for running and measuring the port. See README.md.
#
#   tools/port/emu/build.sh [MELONDS_SOURCE_DIRECTORY]
#
# Without an argument, the melonDS revision that melonds.patch was made for is downloaded from GitHub.
# Needs cmake, ninja or make, and a C++17 compiler. JOBS sets the number of parallel jobs (default 3).
set -e
REVISION=068ef39083b4983819ee4ee25c748ff4be59f049
here=$(cd "$(dirname "$0")" && pwd)
out=$here/../../../build/port/emu
mkdir -p "$out"
out=$(cd "$out" && pwd)
src=$out/melonDS
stamp="$REVISION $(cksum < "$here/melonds.patch") ${1:-}"

if [ "$(cat "$src/.dsi-run" 2>/dev/null)" != "$stamp" ]; then
    rm -rf "$src"
    mkdir "$src"
    if [ -n "$1" ]; then
        (cd "$1" && tar cf - --exclude=.git .) | tar xf - -C "$src"
    else
        curl -fL -o "$out/melonDS.tar.gz" "https://codeload.github.com/melonDS-emu/melonDS/tar.gz/$REVISION"
        tar xzf "$out/melonDS.tar.gz" -C "$src" --strip-components=1
        rm "$out/melonDS.tar.gz"
    fi
    patch -d "$src" -p1 < "$here/melonds.patch"
    cat >> "$src/CMakeLists.txt" <<'END'
add_executable(dsi-run dsi_run.cpp)
target_link_libraries(dsi-run PRIVATE core teakra pthread)
END
    echo "$stamp" > "$src/.dsi-run"
fi

cp "$here/dsi_run.cpp" "$src/dsi_run.cpp"
cmake -S "$src" -B "$out/obj" -DCMAKE_BUILD_TYPE=Release -DBUILD_QT_SDL=OFF \
    -DENABLE_OGLRENDERER=OFF -DENABLE_GDBSTUB=OFF > "$out/cmake.log" || { cat "$out/cmake.log"; exit 1; }
cmake --build "$out/obj" -j "${JOBS:-3}"
cp "$out/obj/dsi-run" "$out/dsi-run"
echo "built $out/dsi-run"
