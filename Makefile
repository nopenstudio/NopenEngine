CC ?= cc
AR ?= ar
PYTHON ?= python3
DOTNET ?= dotnet
GLSLANG ?= glslangValidator
PKG_CONFIG ?= pkg-config
NOPEN_SCRIPT ?= ../NopenScript
BUILD ?= build
SANITIZE ?= 0

SHELL := /bin/sh
BUILD_DIR := $(abspath $(BUILD))
RUNTIME := $(abspath $(NOPEN_SCRIPT))/Runtime
COMPILER := $(abspath $(NOPEN_SCRIPT))/Compiler
COMPILE = $(CC) $(CPPFLAGS) -Iui/include $(CFLAGS) -std=c11 -Wall -Wextra -Werror $(SAN_FLAGS)
APP_LINK = $(LDFLAGS) $(SAN_LINK)
ifeq ($(SANITIZE),1)
  SAN_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer
  SAN_LINK := $(SAN_FLAGS) -no-pie
endif

VULKAN_CFLAGS = $(shell $(PKG_CONFIG) --cflags vulkan)
VULKAN_LIBS = $(shell $(PKG_CONFIG) --libs vulkan)
PREVIEW_CFLAGS = $(shell $(PKG_CONFIG) --cflags sdl2 freetype2)
PREVIEW_LIBS = $(shell $(PKG_CONFIG) --libs sdl2 freetype2)
CORE := $(addprefix $(BUILD_DIR)/,ui.o layout.o input.o modern.o crimson.o)
RUNTIME_LIB := $(BUILD_DIR)/runtime/build/libnopen_runtime.so
RUNTIME_SOURCES := $(addprefix $(RUNTIME)/src/,napp_loader.c napp_verifier.c napp_native.c napp_vm.c napp_disasm.c nopen_embed.c nopen_std_native.c)
RUNTIME_FLAGS = -I"$(RUNTIME)/include" -I"$(RUNTIME)/src" $(CFLAGS) -std=c11 -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off $(SAN_FLAGS)
CORE_HEADERS := ui/include/nopenui/ui.h ui/src/internal.h ui/src/utf8.h ui/include/nopenui/modern.h ui/include/nopenui/crimson.h
MANIFEST := $(BUILD_DIR)/nopen.ui.npm2
COMPILER_DLL := $(BUILD_DIR)/compiler/Nopen.Compiler.dll
PREVIEW_APPS := $(addprefix $(BUILD_DIR)/,theme.app launch.app settings.app)
NATIVE_IMPORTS := --native-manifest "$(MANIFEST)" \
	--native-import UI.Durum nopen.ui durum --native-import "UI.Durum Yaz" nopen.ui durumyaz \
	--native-import UI.Girdi nopen.ui girdi --native-import "UI.Metin Yaz" nopen.ui metinyaz \
	--native-import UI.Olay nopen.ui olay --native-import UI.Tema nopen.ui tema \
	--native-import "UI.Tema Yaz" nopen.ui temayaz \
	--native-import UI.Değer nopen.ui deger --native-import "UI.Değer Yaz" nopen.ui degeryaz \
	--native-import UI.Bileşen nopen.ui bilesen \
	--native-import "UI.Olay Bekle" nopen.ui olaybekle \
	--native-import "UI.Izgara Ayarla" nopen.ui izgaraayarla \
	--native-import "UI.Işıltı Ayarla" nopen.ui isiltiayarla \
	--native-import "UI.Parçacık Patlat" nopen.ui parcacikpatlat \
	--native-import "UI.Grafik Güncelle" nopen.ui grafikguncelle

CFLAGS ?= -O2 -g
.DEFAULT_GOAL := all
.PHONY: all test test-runtime vulkan preview run smoke check-runtime

all: $(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui.so.1

$(BUILD_DIR):
	mkdir -p "$@"

$(BUILD_DIR)/%.o: ui/src/%.c $(CORE_HEADERS) | $(BUILD_DIR)
	$(COMPILE) -DNUI_SHARED -DNUI_BUILD -fvisibility=hidden -fPIC -c "$<" -o "$@"

$(BUILD_DIR)/libnopenui.a: $(CORE)
	$(AR) rcs "$@" $^

$(BUILD_DIR)/libnopenui.so.1: $(CORE)
	$(CC) $(LDFLAGS) $(SAN_FLAGS) -shared -Wl,-soname,libnopenui.so.1 $^ -lm -o "$@"
	ln -sf libnopenui.so.1 "$(BUILD_DIR)/libnopenui.so"

$(BUILD_DIR)/test-ui: tests/ui.c $(BUILD_DIR)/libnopenui.a
	$(COMPILE) "$<" "$(BUILD_DIR)/libnopenui.a" $(APP_LINK) -lm -o "$@"

test: $(BUILD_DIR)/test-ui
	"$<"

check-runtime:
	@test -f "$(RUNTIME)/include/nopen_native_context.h" && test -f "$(COMPILER)/Nopen.Compiler.csproj" || \
		{ echo 'Set NOPEN_SCRIPT to a compatible NopenScript checkout. See docs/integration.md.' >&2; exit 1; }

$(RUNTIME_LIB): $(wildcard $(RUNTIME)/src/*.[ch] $(RUNTIME)/include/*.h) | check-runtime
	mkdir -p "$(BUILD_DIR)/runtime"
	$(MAKE) -C "$(BUILD_DIR)/runtime" -f "$(RUNTIME)/Makefile" VPATH="$(RUNTIME)" \
		EMBED_SRCS="$(RUNTIME_SOURCES)" CC="$(CC)" CFLAGS='$(RUNTIME_FLAGS)' LDFLAGS='$(LDFLAGS) $(SAN_FLAGS) -lm -ldl -pthread' build/libnopen_runtime.so

$(COMPILER_DLL): $(shell test ! -d "$(COMPILER)" || find "$(COMPILER)" -type f \( -name '*.cs' -o -name '*.csproj' \) -not -path '*/obj/*' -not -path '*/bin/*') | check-runtime $(BUILD_DIR)
	$(DOTNET) build "$(COMPILER)/Nopen.Compiler.csproj" -c Release -o "$(BUILD_DIR)/compiler" \
		--artifacts-path "$(BUILD_DIR)/dotnet" -nologo

$(MANIFEST) $(BUILD_DIR)/ui_manifest.h &: ui/src/manifest.py | $(BUILD_DIR)
	$(PYTHON) "$<" "$(BUILD_DIR)"

$(BUILD_DIR)/%.app: examples/preview/%.ns $(COMPILER_DLL) $(MANIFEST)
	$(DOTNET) "$(COMPILER_DLL)" compile "$<" -o "$@" $(NATIVE_IMPORTS)

$(BUILD_DIR)/script_%.app: tests/script_%.ns $(COMPILER_DLL) $(MANIFEST)
	$(DOTNET) "$(COMPILER_DLL)" compile "$<" -o "$@" $(NATIVE_IMPORTS)

$(BUILD_DIR)/script.o: ui/src/script.c $(CORE_HEADERS) ui/include/nopenui/script.h $(BUILD_DIR)/ui_manifest.h $(RUNTIME_LIB)
	$(COMPILE) -I"$(BUILD_DIR)" -I"$(RUNTIME)/src" -I"$(RUNTIME)/include" -fPIC -c "$<" -o "$@"

$(BUILD_DIR)/libnopenui_script.a: $(BUILD_DIR)/script.o
	$(AR) rcs "$@" $^

$(BUILD_DIR)/test-runtime: tests/runtime.c $(BUILD_DIR)/libnopenui_script.a $(BUILD_DIR)/libnopenui.a $(RUNTIME_LIB)
	$(COMPILE) "$<" "$(BUILD_DIR)/libnopenui_script.a" "$(BUILD_DIR)/libnopenui.a" $(APP_LINK) \
		-L"$(dir $(RUNTIME_LIB))" -lnopen_runtime -Wl,-rpath,'$$ORIGIN/runtime/build' -lm -o "$@"

test-runtime: $(BUILD_DIR)/test-runtime $(BUILD_DIR)/theme.app $(BUILD_DIR)/launch.app $(BUILD_DIR)/script_state.app $(BUILD_DIR)/script_failure.app $(BUILD_DIR)/script_effects.app
	"$<" "$(BUILD_DIR)/theme.app" "$(BUILD_DIR)/launch.app" "$(BUILD_DIR)/script_state.app" "$(BUILD_DIR)/script_failure.app" "$(BUILD_DIR)/script_effects.app"

$(BUILD_DIR)/%.spv: ui/shaders/ui.% | $(BUILD_DIR)
	$(GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"

$(BUILD_DIR)/shape-%.spv: ui/shaders/shape.% | $(BUILD_DIR)
	$(GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"

$(BUILD_DIR)/glass-frag.spv: ui/shaders/shape.frag | $(BUILD_DIR)
	$(GLSLANG) -V --target-env vulkan1.0 -DNUI_GLASS=1 "$<" -o "$@"

$(BUILD_DIR)/ui_shaders.h: ui/shaders/embed.py $(BUILD_DIR)/vert.spv $(BUILD_DIR)/frag.spv $(BUILD_DIR)/shape-vert.spv $(BUILD_DIR)/shape-frag.spv $(BUILD_DIR)/glass-frag.spv
	$(PYTHON) "$<" "$@" $(filter %.spv,$^)

$(BUILD_DIR)/vulkan.o: ui/src/vulkan.c ui/include/nopenui/vulkan.h $(BUILD_DIR)/ui_shaders.h
	$(COMPILE) $(VULKAN_CFLAGS) -I"$(BUILD_DIR)" -fPIC -c "$<" -o "$@"

$(BUILD_DIR)/libnopenui_vulkan.a: $(BUILD_DIR)/vulkan.o
	$(AR) rcs "$@" $^

vulkan: $(BUILD_DIR)/libnopenui_vulkan.a

$(BUILD_DIR)/nopenium-preview: examples/preview/main.c examples/preview/canvas.c examples/preview/canvas.h examples/preview/font_memory.h examples/preview/msdf.h examples/preview/crimson_icons.inc \
		ui/src/utf8.h ui/include/nopenui/vulkan.h ui/include/nopenui/ui.h ui/include/nopenui/script.h \
		$(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui_vulkan.a $(BUILD_DIR)/libnopenui_script.a $(RUNTIME_LIB)
	$(COMPILE) $(VULKAN_CFLAGS) $(PREVIEW_CFLAGS) -Iui/src examples/preview/main.c examples/preview/canvas.c \
		"$(BUILD_DIR)/libnopenui_vulkan.a" "$(BUILD_DIR)/libnopenui_script.a" "$(BUILD_DIR)/libnopenui.a" \
		$(APP_LINK) $(VULKAN_LIBS) $(PREVIEW_LIBS) -L"$(dir $(RUNTIME_LIB))" -lnopen_runtime \
		-Wl,-rpath,'$$ORIGIN/runtime/build' -lm -o "$@"

preview: $(BUILD_DIR)/nopenium-preview $(PREVIEW_APPS)

run: preview
	"$(BUILD_DIR)/nopenium-preview" $(PREVIEW_ARGS) $(PREVIEW_APPS)

smoke: preview
	"$(BUILD_DIR)/nopenium-preview" --smoke $(PREVIEW_ARGS) $(PREVIEW_APPS)

NOPEN_OS ?= $(if $(wildcard ../nopenos/Makefile),../nopenos,../NopenOS)
NPI_HEADER := $(abspath $(NOPEN_OS))/include/nopenos/nopenium.h
NPI_LIB ?= $(abspath $(NOPEN_OS))/build/libnopenium.a
FT_CFLAGS = $(shell $(PKG_CONFIG) --cflags freetype2)
FT_LIBS = $(shell $(PKG_CONFIG) --libs freetype2)

.PHONY: native
native: $(BUILD_DIR)/nopenium-desktop $(BUILD_DIR)/theme.app $(BUILD_DIR)/launch.app

$(BUILD_DIR)/nopenium-desktop: examples/nopenium/desktop.c examples/preview/canvas.c examples/preview/canvas.h examples/preview/font_memory.h examples/preview/msdf.h examples/preview/crimson_icons.inc \
		$(NPI_HEADER) $(NPI_LIB) $(CORE_HEADERS) ui/include/nopenui/vulkan.h ui/include/nopenui/script.h \
		$(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui_vulkan.a $(BUILD_DIR)/libnopenui_script.a $(RUNTIME_LIB)
	$(COMPILE) $(VULKAN_CFLAGS) $(FT_CFLAGS) -Iui/src -Iexamples/preview -I"$(abspath $(NOPEN_OS))/include" \
		examples/nopenium/desktop.c examples/preview/canvas.c "$(NPI_LIB)" \
		"$(BUILD_DIR)/libnopenui_vulkan.a" "$(BUILD_DIR)/libnopenui_script.a" "$(BUILD_DIR)/libnopenui.a" \
		$(APP_LINK) $(VULKAN_LIBS) $(FT_LIBS) -L"$(dir $(RUNTIME_LIB))" -lnopen_runtime \
		-Wl,-rpath,'$$ORIGIN/runtime/build:$$ORIGIN/../usr/lib' -lm -o "$@"

.PHONY: test-readback
$(BUILD_DIR)/test-readback: tests/readback.c ui/include/nopenui/vulkan.h $(BUILD_DIR)/libnopenui_vulkan.a
	$(COMPILE) $(VULKAN_CFLAGS) "$<" "$(BUILD_DIR)/libnopenui_vulkan.a" $(APP_LINK) $(VULKAN_LIBS) -o "$@"

test-readback: $(BUILD_DIR)/test-readback
	"$<"

SHOWCASE_APPS := $(addprefix $(BUILD_DIR)/,show-dark.app show-opacity.app show-notice.app launch.app)
.PHONY: showcase run-showcase verify-showcase
showcase: $(BUILD_DIR)/nopenium-showcase $(SHOWCASE_APPS)

$(BUILD_DIR)/show-%.app: examples/showcase/%.ns $(COMPILER_DLL) $(MANIFEST)
	$(DOTNET) "$(COMPILER_DLL)" compile "$<" -o "$@" $(NATIVE_IMPORTS)

$(BUILD_DIR)/nopenium-showcase: examples/showcase/main.c examples/showcase/view.c examples/showcase/view.h \
		examples/preview/canvas.c examples/preview/canvas.h examples/preview/font_memory.h examples/preview/msdf.h examples/preview/crimson_icons.inc $(CORE_HEADERS) ui/include/nopenui/vulkan.h ui/include/nopenui/script.h \
		$(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui_vulkan.a $(BUILD_DIR)/libnopenui_script.a $(RUNTIME_LIB)
	$(COMPILE) $(VULKAN_CFLAGS) $(PREVIEW_CFLAGS) -Iui/src -Iexamples/preview \
		examples/showcase/main.c examples/showcase/view.c examples/preview/canvas.c \
		"$(BUILD_DIR)/libnopenui_vulkan.a" "$(BUILD_DIR)/libnopenui_script.a" "$(BUILD_DIR)/libnopenui.a" \
		$(APP_LINK) $(VULKAN_LIBS) $(PREVIEW_LIBS) -L"$(dir $(RUNTIME_LIB))" -lnopen_runtime \
		-Wl,-rpath,'$$ORIGIN/runtime/build' -lm -o "$@"

run-showcase: showcase
	"$(BUILD_DIR)/nopenium-showcase" "$(BUILD_DIR)"

verify-showcase: showcase
	"$(BUILD_DIR)/nopenium-showcase" "$(BUILD_DIR)" --verify

.PHONY: native-showcase
native-showcase: native $(BUILD_DIR)/nopenium-showcase-npi $(SHOWCASE_APPS)

$(BUILD_DIR)/nopenium-showcase-npi: examples/showcase/native.c examples/showcase/view.c examples/showcase/view.h \
		examples/preview/canvas.c examples/preview/canvas.h examples/preview/font_memory.h examples/preview/msdf.h examples/preview/crimson_icons.inc $(CORE_HEADERS) ui/include/nopenui/vulkan.h ui/include/nopenui/script.h \
		$(NPI_HEADER) $(NPI_LIB) $(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui_vulkan.a $(BUILD_DIR)/libnopenui_script.a $(RUNTIME_LIB)
	$(COMPILE) $(VULKAN_CFLAGS) $(FT_CFLAGS) -Iui/src -Iexamples/preview -I"$(abspath $(NOPEN_OS))/include" \
		examples/showcase/native.c examples/showcase/view.c examples/preview/canvas.c "$(NPI_LIB)" \
		"$(BUILD_DIR)/libnopenui_vulkan.a" "$(BUILD_DIR)/libnopenui_script.a" "$(BUILD_DIR)/libnopenui.a" \
		$(APP_LINK) $(VULKAN_LIBS) $(FT_LIBS) -L"$(dir $(RUNTIME_LIB))" -lnopen_runtime \
		-Wl,-rpath,'$$ORIGIN/runtime/build:$$ORIGIN/../usr/lib' -lm -o "$@"

.PHONY: test-modern
test-modern: $(BUILD_DIR)/test-modern
	"$<"

$(BUILD_DIR)/test-modern: tests/modern.c $(BUILD_DIR)/libnopenui.a
	$(COMPILE) "$<" "$(BUILD_DIR)/libnopenui.a" $(APP_LINK) -lm -o "$@"

ORBIT_SOURCES := $(addprefix examples/orbit/,main.c model.c painter.c home.c worker.c verify.c desktop.c wallpaper.c)
ORBIT_HEADERS := $(addprefix examples/orbit/,model.h orbit.h cursor.inc launcher_icon.inc) \
	$(addprefix $(abspath $(NOPEN_OS))/include/nopenos/,orbit.h orbit_admin.h sandbox.h roots.h)
.PHONY: orbit test-orbit
orbit: $(BUILD_DIR)/nopenium-orbit $(BUILD_DIR)/launch.app

$(BUILD_DIR)/nopenium-orbit: $(ORBIT_SOURCES) $(ORBIT_HEADERS) $(NPI_HEADER) $(NPI_LIB) \
		examples/preview/canvas.c examples/preview/canvas.h examples/preview/font_memory.h examples/preview/msdf.h examples/preview/crimson_icons.inc $(CORE_HEADERS) \
		$(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui_vulkan.a $(BUILD_DIR)/libnopenui_script.a $(RUNTIME_LIB)
	$(COMPILE) $(VULKAN_CFLAGS) $(FT_CFLAGS) $(shell $(PKG_CONFIG) --cflags libjpeg) -Iui/src -Iexamples/preview -I"$(abspath $(NOPEN_OS))/include" \
		$(ORBIT_SOURCES) examples/preview/canvas.c "$(NPI_LIB)" \
		"$(BUILD_DIR)/libnopenui_vulkan.a" "$(BUILD_DIR)/libnopenui_script.a" "$(BUILD_DIR)/libnopenui.a" \
		$(APP_LINK) $(VULKAN_LIBS) $(FT_LIBS) $(shell $(PKG_CONFIG) --libs libjpeg) -L"$(dir $(RUNTIME_LIB))" -lnopen_runtime \
		-Wl,--export-dynamic-symbol=memfd_create -Wl,-rpath,'$$ORIGIN/runtime/build:$$ORIGIN/../usr/lib' -lm -o "$@"

test-orbit: orbit
	mkdir -p "$(BUILD_DIR)/orbit-captures"
	"$(BUILD_DIR)/nopenium-orbit" --verify "$(BUILD_DIR)/orbit-captures" "$(BUILD_DIR)/launch.app"

.PHONY: test-frame
test-frame: $(BUILD_DIR)/libnopenui.a $(BUILD_DIR)/libnopenui_vulkan.a
	$(COMPILE) $(VULKAN_CFLAGS) $(FT_CFLAGS) -Iui/src -Iexamples/preview tests/frame.c examples/preview/canvas.c $^ $(APP_LINK) $(VULKAN_LIBS) $(FT_LIBS) -lm -o "$(BUILD_DIR)/test-frame"
	"$(BUILD_DIR)/test-frame"
