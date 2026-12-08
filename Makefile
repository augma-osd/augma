PREVIEW_DIR ?= out/preview

.PHONY: preview board generic install nested clean

preview:
	@if [ ! -d build-preview ]; then \
		meson setup build-preview -Dcompositor=disabled -Dwayland=disabled -Dplatforms=[]; \
	fi
	ninja -C build-preview
	./build-preview/osd/augma-osd --render-preview $(PREVIEW_DIR)

board:
	@if [ ! -d build ]; then \
		meson setup build -Dbuildtype=release -Dplatforms=xcode6 -Ddefault_profile=sharp-4sc00as1 -Dprefix=/usr; \
	fi
	ninja -C build

generic:
	@if [ ! -d build-generic ]; then \
		meson setup build-generic -Dcompositor=enabled -Dwayland=enabled -Dplatforms=[] -Dprefix=/usr; \
	fi
	ninja -C build-generic

install:
	ninja -C build install

nested:
	tools/run-nested.sh

clean:
	rm -rf build build-generic build-preview out
