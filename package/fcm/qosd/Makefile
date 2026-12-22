include $(TOPDIR)/rules.mk

PKG_NAME:=qosd
PKG_VERSION:=1.0.0
PKG_RELEASE:=4
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

TARGET_CFLAGS += -Werror=implicit-function-declaration

define Package/qosd
  SECTION:=Base system
  CATEGORY:=Base system
  TITLE:=FanchmWrt QoS service
  DEPENDS:=+fwxd +libubox +libubus +libblobmsg-json +libuci +tc-full +nftables +kmod-sched-core
endef

define Package/qosd/description
  Manage per-device and IPv4 range traffic limits.
endef

define Package/qosd/conffiles
/etc/config/fwx_qos
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	cp -rf ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR) \
		CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS) -I$(STAGING_DIR)/usr/include" \
		LIBS="$(TARGET_LDFLAGS) -lubox -lubus -lblobmsg_json -luci"
endef

define Package/qosd/install
	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/qosd $(1)/usr/bin/qosd
	$(INSTALL_BIN) ./files/qosd.init $(1)/etc/init.d/qosd
	$(INSTALL_CONF) ./files/fwx_qos.config $(1)/etc/config/fwx_qos
endef

$(eval $(call BuildPackage,qosd))
