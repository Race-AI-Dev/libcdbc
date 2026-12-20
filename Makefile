# libcdbc — Compiled DBC for CAN signal decoding.
# Copyright (c) 2026 Race-AI. MIT License. See LICENSE file.
#
# Convenience wrapper around cmake. The real build system is CMakeLists.txt.

BUILD_DIR    ?= build
XCFW_OUT     = bindings/swift/libcdbc.xcframework
CMAKE_CROSS  = -DCDBC_BUILD_TESTS=OFF -DCDBC_BUILD_CLI=OFF

.PHONY: all test demo clean distclean xcframework xcode vsproject

all:
	cmake -S . -B $(BUILD_DIR)
	cmake --build $(BUILD_DIR)

test: all
	cd $(BUILD_DIR) && ctest --output-on-failure

demo: all
	$(BUILD_DIR)/check-frame data/cdbc/bench.cdbc 0x321 E02E581B7B000100 RPM 3000 rpm 0
	$(BUILD_DIR)/check-frame data/cdbc/obd2.cdbc 0x7E8 04410C2EE0000000 RPM 3000 rpm 0

clean:
	cmake --build $(BUILD_DIR) --target clean 2>/dev/null || true

distclean:
	rm -rf build build-*
	rm -rf $(XCFW_OUT)
	rm -rf bindings/swift/.build
	rm -rf bindings/python/__pycache__
	rm -f bindings/python/libcdbc.dylib bindings/python/libcdbc.so
	rm -f libcdbc.xcframework.zip

xcode: # macOS only
	@command -v xcodebuild >/dev/null 2>&1 || { echo "Error: Xcode required"; exit 1; }
	cmake -S . -B build-xcode -G Xcode
	@echo "==> Open: build-xcode/libcdbc.xcodeproj"

vsproject: # Windows only
	cmake -S . -B build-vs -G "Visual Studio 17 2022"
	@echo "==> Open: build-vs/libcdbc.sln"

xcframework: # macOS only — requires Xcode
	@command -v xcodebuild >/dev/null 2>&1 || { echo "Error: xcodebuild not found (macOS + Xcode required)"; exit 1; }
	@echo "==> Building macOS (arm64)..."
	cmake -S . -B build-macos -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 $(CMAKE_CROSS)
	cmake --build build-macos --target cdbc
	@echo "==> Building iOS (arm64)..."
	cmake -S . -B build-ios-arm64 \
		-DCMAKE_SYSTEM_NAME=iOS \
		-DCMAKE_OSX_ARCHITECTURES=arm64 \
		-DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 $(CMAKE_CROSS)
	cmake --build build-ios-arm64 --target cdbc
	@echo "==> Building iOS Simulator (arm64 + x86_64)..."
	cmake -S . -B build-ios-sim \
		-DCMAKE_SYSTEM_NAME=iOS \
		-DCMAKE_OSX_SYSROOT=iphonesimulator \
		"-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" \
		-DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 $(CMAKE_CROSS)
	cmake --build build-ios-sim --target cdbc
	@echo "==> Creating xcframework..."
	rm -rf $(XCFW_OUT)
	xcodebuild -create-xcframework \
		-library build-macos/libcdbc.a     -headers include \
		-library build-ios-arm64/libcdbc.a  -headers include \
		-library build-ios-sim/libcdbc.a    -headers include \
		-output $(XCFW_OUT)
	@for slice in $(XCFW_OUT)/*/; do \
		mkdir -p "$$slice/Headers"; \
		printf 'module Clibcdbc {\n    header "cdbc/cdbc.h"\n    export *\n}\n' \
			> "$$slice/Headers/module.modulemap"; \
	done
	@echo "==> Done: $(XCFW_OUT)"
