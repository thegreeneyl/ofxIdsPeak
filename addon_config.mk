meta:
	ADDON_NAME = ofxIdsPeak
	ADDON_DESCRIPTION = IDS peak genericSDK wrapper for openFrameworks
	ADDON_AUTHOR = omnivisu
	ADDON_TAGS = "camera" "machine vision" "ids" "uEye"

common:
	ADDON_DEPENDENCIES = ofxGui

# macOS (and any non-Linux host) has no IDS peak SDK, so the grabber cannot be
# built here. Exclude its source from the compile so the addon degrades to a
# harmless no-op; the consuming app is expected to define OMNIVISU_NO_CAMERA and
# run from recorded playback instead. (The src include path is left in place --
# the header is inert on macOS via its own __APPLE__ guard -- because the OF
# build system does not reset ADDON_INCLUDES_EXCLUDE between addons, so setting
# it here would wrongly strip the following addons' include dirs.)
osx:
	ADDON_SOURCES_EXCLUDE = src/ofxIdsPeakGrabber.cpp

linux64:
	ADDON_INCLUDES = src
	IDS_PEAK_HEADER_ROOT := $(patsubst %/peak/peak.hpp,%,$(shell find /usr/include /usr/local/include /opt/ids /opt/ids-peak -path '*/peak/peak.hpp' 2>/dev/null | head -n1))
	IDS_PEAK_IPL_ROOT := $(patsubst %/peak_ipl/peak_ipl.hpp,%,$(shell find /usr/include /usr/local/include /opt/ids /opt/ids-peak -path '*/peak_ipl/peak_ipl.hpp' 2>/dev/null | head -n1))
	ADDON_INCLUDES += $(IDS_PEAK_HEADER_ROOT)
	ADDON_INCLUDES += $(IDS_PEAK_IPL_ROOT)
	ADDON_INCLUDES += /usr/include/ids_peak
	ADDON_INCLUDES += /usr/include/ids_peak_ipl
	ADDON_INCLUDES += /usr/include/ids_peak-1.0
	ADDON_INCLUDES += /usr/include/ids_peak_ipl-1.0
	ADDON_CFLAGS += $(shell pkg-config --cflags ids_peak ids_peak_ipl 2>/dev/null)
	ADDON_LDFLAGS += $(shell pkg-config --libs ids_peak ids_peak_ipl 2>/dev/null)
	ADDON_LDFLAGS += -L/usr/lib/x86_64-linux-gnu/ids-peak
	ADDON_LDFLAGS += -L/usr/local/lib/x86_64-linux-gnu/ids-peak
	ADDON_LDFLAGS += -lids_peak -lids_peak_ipl

linux:
	ADDON_INCLUDES = src
	IDS_PEAK_HEADER_ROOT := $(patsubst %/peak/peak.hpp,%,$(shell find /usr/include /usr/local/include /opt/ids /opt/ids-peak -path '*/peak/peak.hpp' 2>/dev/null | head -n1))
	IDS_PEAK_IPL_ROOT := $(patsubst %/peak_ipl/peak_ipl.hpp,%,$(shell find /usr/include /usr/local/include /opt/ids /opt/ids-peak -path '*/peak_ipl/peak_ipl.hpp' 2>/dev/null | head -n1))
	ADDON_INCLUDES += $(IDS_PEAK_HEADER_ROOT)
	ADDON_INCLUDES += $(IDS_PEAK_IPL_ROOT)
	ADDON_INCLUDES += /usr/include/ids_peak
	ADDON_INCLUDES += /usr/include/ids_peak_ipl
	ADDON_INCLUDES += /usr/include/ids_peak-1.0
	ADDON_INCLUDES += /usr/include/ids_peak_ipl-1.0
	ADDON_CFLAGS += $(shell pkg-config --cflags ids_peak ids_peak_ipl 2>/dev/null)
	ADDON_LDFLAGS += $(shell pkg-config --libs ids_peak ids_peak_ipl 2>/dev/null)
	ADDON_LDFLAGS += -L/usr/lib/x86_64-linux-gnu/ids-peak
	ADDON_LDFLAGS += -L/usr/local/lib/x86_64-linux-gnu/ids-peak
	ADDON_LDFLAGS += -lids_peak -lids_peak_ipl
