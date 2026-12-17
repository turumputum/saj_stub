idf_component_register(SRCS "main.c" "probe.c" "archive.c" INCLUDE_DIRS "." PRIV_REQUIRES driver esp_timer esp_driver_usb_serial_jtag esp_partition esp_hw_support)
