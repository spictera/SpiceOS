# Git sources owned by the build. Existing checkouts are left in place.
BROWSER_CHECKOUTS := $(addprefix third_party/,netsurf libhubbub libparserutils libdom libcss libwapcaplet libnsutils uzlib freetype brotli quickjs harfbuzz fribidi musl)

BROWSER_BUILD_CHECKOUTS := $(filter-out third_party/netsurf third_party/libnsutils,$(BROWSER_CHECKOUTS))
GIT_SOURCE_DIRS := $(LWIP_DIR) $(LVGL_DIR) $(TLS_DIR) $(ESPEAK_DIR) $(BROWSER_CHECKOUTS)
FRIBIDI_TABLES := $(addprefix third_party/fribidi/lib/,bidi-type.tab.i mirroring.tab.i brackets.tab.i fribidi-unicode-version.h)

.PHONY: fetch-third-party
fetch-third-party: $(GIT_SOURCE_DIRS) $(WAMR) $(FRIBIDI_TABLES)

$(LWIP_DIR):
	python3 tools/checkout_dependency.py "$@" https://github.com/lwip-tcpip/lwip.git 0a0452b2c39bdd91e252aef045c115f88f6ca773

$(ESPEAK_DIR):
	python3 tools/checkout_dependency.py "$@" https://github.com/espeak-ng/espeak-ng.git ee9fa7cc4704d683020526f47a9655f14c8d5f4c

$(LVGL_DIR):
	python3 tools/checkout_dependency.py "$@" https://github.com/lvgl/lvgl.git 7f07a129e8d77f4984fff8e623fd5be18ff42e74 --patch workbench/lvgl-cheri.patch

$(TLS_DIR):
	python3 tools/checkout_dependency.py "$@" https://github.com/Mbed-TLS/mbedtls.git 0bebf8b8c7f07abe3571ded48a11aa907a1ffb20

$(BROWSER_CHECKOUTS):
	python3 apps/browser/fetch_sources.py "$(@F)"

$(FRIBIDI_TABLES) &: | third_party/fribidi
	@if test ! -f "$@"; then python3 apps/browser/fetch_sources.py fribidi; fi

WebKit:
	python3 tools/checkout_dependency.py "$@" https://github.com/WebKit/WebKit.git 78c26c626da9a882c878c9e055c1a148d093eb3c

# A requested source file can trigger cloning even for direct object builds.
define missing-checkout-file
.PRECIOUS: $(1)/%
$(1)/%: | $(1)
	@test -f "$$@" || { echo "Missing required source file: $$@"; exit 1; }
endef
MISSING_GIT_SOURCE_DIRS := $(filter-out $(wildcard $(GIT_SOURCE_DIRS)),$(GIT_SOURCE_DIRS))
$(foreach checkout,$(MISSING_GIT_SOURCE_DIRS),$(eval $(call missing-checkout-file,$(checkout))))

$(WORKBENCH_OBJECTS) test-lvgl-memory: | $(LVGL_DIR)
test-browser-javascript: | build/browser/libcss-native-patches.stamp
