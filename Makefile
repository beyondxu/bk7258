# SDK entry point: AP/CP builds, generated partitions and packaging.
# Select the board wiring at build time. Existing explicit project builds still work.
ifneq ($(origin PRINTER_SINGLE_BK),undefined)
ifeq ($(PRINTER_SINGLE_BK),1)
override PROJECT_DIR := $(CURDIR)/sample_project-release-v3.1.1.8/bluetooth/dm_gatt_server
PRINTER_BUILD_SUFFIX := _single_bk
export PRINTER_SINGLE_BK
# The SDK GPIO defaults are built outside the printer component.
override export EXTRA_CPPFLAGS += -DPRINTER_SINGLE_BK=1
PRINTER_FIRMWARE_NAME := bk7258-single-bk-all-app.bin
else ifeq ($(PRINTER_SINGLE_BK),0)
override PROJECT_DIR := $(CURDIR)/sample_project-release-v3.1.1.8/bluetooth/dm_gatt_server
PRINTER_FIRMWARE_NAME := bk7258-hc32-all-app.bin
else
$(error PRINTER_SINGLE_BK must be 0 or 1)
endif
endif
include tools/build_main.mk
