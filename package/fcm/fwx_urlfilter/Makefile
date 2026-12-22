include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=fwx-urlfilter
PKG_RELEASE:=2
include $(INCLUDE_DIR)/package.mk

define KernelPackage/fwx-urlfilter
  SUBMENU:=Netfilter Extensions
  TITLE:=Independent HTTP Host and TLS SNI filter
  FILES:=$(PKG_BUILD_DIR)/fwx_urlfilter.ko
  AUTOLOAD:=$(call AutoLoad,47,fwx_urlfilter,1)
  DEPENDS:=+kmod-nf-conntrack
endef

define Build/Compile
	$(MAKE) -C "$(LINUX_DIR)" $(KERNEL_MAKE_FLAGS) M="$(PKG_BUILD_DIR)" modules
endef

define Build/InstallDev
	$(INSTALL_DIR) $(1)/usr/include
	$(CP) ./src/urlfilter_proto.h $(1)/usr/include/
endef

$(eval $(call KernelPackage,fwx-urlfilter))
