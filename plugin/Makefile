# KeeKee Resolver Film Look — OpenFX plugin build (based on Speak)
#
#   macOS:  make            (universal arm64 + x86_64, Metal + OpenCL)
#   Linux:  make            (OpenCL)
#   Install locally: sudo make install

UNAME_SYSTEM := $(shell uname -s)

PLUGIN_NAME = KeeKeeResolverFilmLook
PLUGIN_BIN = $(PLUGIN_NAME).ofx
PLUGIN_BUNDLE = $(PLUGIN_NAME).ofx.bundle
RESOURCES_DIR = $(PLUGIN_BUNDLE)/Contents/Resources

CXXFLAGS = -O3 -std=c++14 -fvisibility=hidden -I../ofx/include -I../ofx/Support/include

ifeq ($(UNAME_SYSTEM), Linux)
	AMDAPP_PATH ?= /opt/AMDAPP
	CXXFLAGS += -I${AMDAPP_PATH}/include -fPIC
	LDFLAGS = -shared -fvisibility=hidden
	BUNDLE_DIR = $(PLUGIN_BUNDLE)/Contents/Linux-x86-64/
	GPU_OBJ = SpeakOpenCLKernel.o
else
	# Deployment target matters: without it the binary inherits the build
	# SDK's minimum OS and silently refuses to load on older Macs (Resolve
	# then logs "plugin not supported on this platform, is being skipped").
	MACOS_MIN = -mmacosx-version-min=11.0
	ARCH_FLAGS = -arch arm64 -arch x86_64 ${MACOS_MIN}
	CXXFLAGS += ${ARCH_FLAGS}
	LDFLAGS = -bundle -fvisibility=hidden -F/Library/Frameworks -framework OpenCL -framework Metal -framework AppKit
	LDFLAGS += ${ARCH_FLAGS}
	BUNDLE_DIR = $(PLUGIN_BUNDLE)/Contents/MacOS/
	GPU_OBJ = SpeakMetalKernel.o SpeakOpenCLKernel.o
endif

all: $(PLUGIN_BIN) resources

# The baked stock tables (tools/bake) ride in the bundle; the plugin reads them
# from Contents/Resources/{stocks,prints} at render time. Copied fresh on every
# make so a re-bake can never leave stale tables behind.
resources: $(PLUGIN_BIN)
	rm -rf $(RESOURCES_DIR)/stocks $(RESOURCES_DIR)/prints
	mkdir -p $(RESOURCES_DIR)
	cp -R ../stocks ../prints $(RESOURCES_DIR)/

.PHONY: all resources clean install

$(PLUGIN_BIN): SpeakOfxMain.o SpeakPlugin.o ${GPU_OBJ} ofxsCore.o ofxsImageEffect.o ofxsInteract.o ofxsLog.o ofxsMultiThread.o ofxsParams.o ofxsProperty.o ofxsPropertyValidation.o
	$(CXX) $^ -o $@ $(LDFLAGS)
	mkdir -p $(BUNDLE_DIR)
	cp $(PLUGIN_BIN) $(BUNDLE_DIR)
	cp Info.plist $(PLUGIN_BUNDLE)/Contents/ 2>/dev/null || true

SpeakMetalKernel.o: SpeakMetalKernel.mm
	$(CXX) -c $< $(CXXFLAGS)

%.o: ../ofx/Support/Library/%.cpp
	$(CXX) -c $< $(CXXFLAGS)

clean:
	rm -f *.o *.ofx
	rm -fr $(PLUGIN_BUNDLE)

install: all
	mkdir -p /Library/OFX/Plugins
	cp -fr $(PLUGIN_BUNDLE) /Library/OFX/Plugins
