
define Device/ebyte_e890
  IMAGE_SIZE := 32448k
  DEVICE_VENDOR := Ebyte
  DEVICE_MODEL := E890 LG12
  DEVICE_VARIANT := 32M
  DEVICE_PACKAGES := kmod-usb2 kmod-usb-ohci kmod-spi-gpio kmod-spi-dev
endef
TARGET_DEVICES += ebyte_e890
