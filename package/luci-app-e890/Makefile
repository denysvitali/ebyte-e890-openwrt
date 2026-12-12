include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-e890
PKG_VERSION:=1.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/luci-app-e890
  SECTION:=luci
  CATEGORY:=LuCI
  TITLE:=E890 LoRa gateway management
  DEPENDS:=+e890-radio +luci-base +rpcd-mod-ucode
endef

define Package/luci-app-e890/conffiles
/etc/config/e890_forward
endef

define Build/Compile
endef

define Package/luci-app-e890/install
	$(INSTALL_DIR) $(1)/www
	$(CP) ./htdocs/. $(1)/www/
	$(CP) ./root/. $(1)/
	chmod 600 $(1)/etc/config/e890_forward
endef

$(eval $(call BuildPackage,luci-app-e890))
