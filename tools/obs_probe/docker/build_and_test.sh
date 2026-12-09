#!/usr/bin/env bash
# Builds obs_probe and runs its tests in the Linux container: the source is
# mounted at /src and a build volume at /build. Extra arguments go to the test
# runner (e.g. --gtest_filter=ObsProbeRunnerTest.*).
set -euo pipefail

cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build /build
/build/bin/obs_probe_tests "$@"
echo "[obs_probe] OK"
