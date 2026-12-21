# `build` is also the output directory, so without .PHONY `make build` is a
# no-op once it exists and a source change never reaches the toolkits.
.PHONY: clean build build_android build_windows

clean:
	rm -rf build || true

build:
	mkdir -p build
	gcc -o ./build/extractfv ./extractfv.c -llzma

build_android:
	mkdir -p build
	bash ./tools/build_extractfv_android.sh

build_windows:
	mkdir -p build
	bash ./tools/build_extractfv_windows.sh