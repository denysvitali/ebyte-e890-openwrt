include $(TOPDIR)/rules.mk

PKG_NAME:=e890-radio
PKG_VERSION:=2.1.0
PKG_RELEASE:=6
PKG_SOURCE:=sx1302_hal-$(PKG_VERSION).tar.gz
PKG_SOURCE_URL:=https://codeload.github.com/Lora-net/sx1302_hal/tar.gz/refs/tags
PKG_SOURCE_URL_FILE:=V$(PKG_VERSION)
PKG_HASH:=4b62aa6a83ad449c68fdd844fc35024586c9faabca3c5a90a2544735b380de5b
PKG_BUILD_DIR:=$(BUILD_DIR)/sx1302_hal-$(PKG_VERSION)
PKG_LICENSE:=GPL-2.0-only AND BSD-3-Clause
PKG_LICENSE_FILES:=LICENSE.TXT

include $(INCLUDE_DIR)/package.mk

define Package/e890-radio
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=E890 SPI binding and SX1302 family receiver
  DEPENDS:=+kmod-spi-dev +kmod-spi-gpio +libuci +libubox +libjson-c
endef

HAL_FLAGS:=CROSS_COMPILE="$(TARGET_CROSS)" CFLAGS="$(TARGET_CFLAGS) -std=c99 -Iinc -I. -I../libtools/inc"

define Package/e890-radio/conffiles
/etc/config/e890_lora
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR)/libtools $(HAL_FLAGS) libtinymt32.a
	$(MAKE) -C $(PKG_BUILD_DIR)/libloragw $(HAL_FLAGS) libloragw.a
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-I$(PKG_BUILD_DIR)/libloragw/inc -I$(PKG_BUILD_DIR)/libtools/inc \
		$(CURDIR)/src/e890-radio.c $(CURDIR)/src/monitor.c $(CURDIR)/src/history.c $(CURDIR)/src/uplink.c \
		$(CURDIR)/src/rxconfig.c $(CURDIR)/src/downlink.c $(CURDIR)/src/txparse.c \
		$(PKG_BUILD_DIR)/libloragw/libloragw.a \
		$(PKG_BUILD_DIR)/libtools/libtinymt32.a -luci -lubox -ljson-c -pthread -lm -o $(PKG_BUILD_DIR)/e890-radio
endef

define Package/e890-radio/install
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/etc/init.d $(1)/etc/config $(1)/usr/share/licenses/e890-radio
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/e890-radio $(1)/usr/sbin/
	$(INSTALL_BIN) ./files/e890-spi ./files/e890-radio $(1)/etc/init.d/
	$(INSTALL_CONF) ./files/e890_lora $(1)/etc/config/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/LICENSE.TXT $(1)/usr/share/licenses/e890-radio/
endef

$(eval $(call BuildPackage,e890-radio))
