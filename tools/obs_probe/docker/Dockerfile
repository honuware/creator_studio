# Linux build gate for obs_probe. Debian trixie packages Qt 6.8.2 (including
# Qt WebSockets) and GoogleTest, so no Conan and no Qt download are needed.
#
#   docker build -t creator_studio_qt_build:latest tools/obs_probe/docker
#
# Then run docker/build_and_test.sh in it; README.md has the full command.
FROM debian:trixie

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        ca-certificates \
        cmake \
        g++ \
        libgtest-dev \
        ninja-build \
        qt6-base-dev \
        qt6-websockets-dev \
 && rm -rf /var/lib/apt/lists/*
