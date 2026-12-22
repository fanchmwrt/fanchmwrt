include $(TOPDIR)/rules.mk

PKG_NAME:=urlfilterd
PKG_VERSION:=1.0.0
PKG_RELEASE:=2
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
TARGET_CFLAGS += -D_GNU_SOURCE
include $(INCLUDE_DIR)/package.mk

define Package/urlfilterd
  SECTION:=net
  CATEGORY:=Network
  TITLE:=Independent URL filter service
  DEPENDS:=+kmod-fwx-urlfilter +libubox +libubus +libblobmsg-json +libjson-c +libuci
endef

define Package/urlfilterd/conffiles
/etc/config/urlfilter
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR) CC="$(TARGET_CC)" \
		CFLAGS="$(TARGET_CFLAGS) -I$(STAGING_DIR)/usr/include -Wall -Werror=implicit-function-declaration" \
		LIBS="$(TARGET_LDFLAGS) -lubox -lubus -lblobmsg_json -ljson-c -luci"
endef

define Package/urlfilterd/install
	$(INSTALL_DIR) $(1)/usr/bin $(1)/etc/config $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/urlfilterd $(1)/usr/bin/
	$(INSTALL_CONF) ./files/urlfilter.config $(1)/etc/config/urlfilter
	$(INSTALL_BIN) ./files/urlfilterd.init $(1)/etc/init.d/urlfilterd
endef

$(eval $(call BuildPackage,urlfilterd))
