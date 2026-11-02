#!/bin/sh
set -eu

mode=${1:-local}

case "$mode" in
	local)
		cmake -S . -B build -G Ninja
		cmake --build build --target OpenForkMeasure --parallel
		echo "Local app: build/OpenForkMeasure.app"
		;;
	test)
		cmake -S . -B build -G Ninja
		cmake --build build --parallel
		ctest --test-dir build --output-on-failure
		;;
	deploy)
		cmake -S . -B build-deploy -G Ninja -DCMAKE_BUILD_TYPE=Release
		cmake --build build-deploy --target OpenForkMeasureDeploy --parallel
		echo "Deploy ZIP: build-deploy/deploy/OpenForkMeasure-macOS.zip"
		;;
	clean)
		rm -rf build build-deploy build-cmake build-measurement-sanitized build-qt6-opengl
		;;
	*)
		echo "Usage: $0 [local|test|deploy|clean]" >&2
		exit 1
		;;
esac
