#!/usr/bin/env bash
set -e

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

ACTION="${1:-build}"

case "$ACTION" in
    configure)
        echo "==> Configuring CMake (Debug, capped)..."
        cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DDRISHTI_BUILD_APP=ON -DDRISHTI_BUILD_SERVER=ON
        ;;
    build)
        echo "==> Building (capped to 2 jobs)..."
        cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DDRISHTI_BUILD_APP=ON -DDRISHTI_BUILD_SERVER=ON
        cmake --build build -j2
        ;;
    test)
        echo "==> Building and running CTest..."
        cmake --build build -j2
        ctest --test-dir build --output-on-failure
        ./build/tests/drishti_tests
        QT_QPA_PLATFORM=offscreen HOME="$ROOT_DIR/build/test-home" ./build/tests/drishti_core_tests
        ;;
    run-app)
        echo "==> Launching DrishtiRemote app..."
        ./build/src/app/DrishtiRemote
        ;;
    run-server)
        echo "==> Launching DrishtiRelay server..."
        ./build/src/server/DrishtiRelay
        ;;
    clean)
        echo "==> Cleaning build directory..."
        rm -rf build
        ;;
    *)
        echo "Usage: $0 {configure|build|test|run-app|run-server|clean}"
        exit 1
        ;;
esac
