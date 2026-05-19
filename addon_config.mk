meta:
	ADDON_NAME = ofxIdsPeak
	ADDON_DESCRIPTION = IDS peak genericSDK wrapper for openFrameworks
	ADDON_AUTHOR = omnivisu
	ADDON_TAGS = "camera" "machine vision" "ids" "uEye"

common:
	ADDON_DEPENDENCIES = ofxGui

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
