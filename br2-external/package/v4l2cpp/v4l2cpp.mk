################################################################################
#
# v4l2cpp
#
################################################################################

V4L2CPP_VERSION = c165469e94521b767b548c2b34dcbb57a027bb01
V4L2CPP_SITE = https://github.com/mpromonet/libv4l2cpp
V4L2CPP_SITE_METHOD = git
V4L2CPP_LICENSE = Unlicense
V4L2CPP_LICENSE_FILES = LICENSE
V4L2CPP_INSTALL_STAGING = YES
V4L2CPP_DEPENDENCIES = live555-legacy log4cpp

V4L2CPP_CXXFLAGS = $(TARGET_CFLAGS) -std=gnu++11 -fPIC

ifeq ($(BR2_ENABLE_LOCALE),)
V4L2CPP_CXXFLAGS += -DLOCALE_NOT_USED
endif

define V4L2CPP_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) CC="$(TARGET_CC)" CXX="$(TARGET_CXX)" AR="$(TARGET_AR)" \
		EXTRA_CXXFLAGS="$(V4L2CPP_CXXFLAGS)" -C $(@D) all
endef

define V4L2CPP_INSTALL_STAGING_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) PREFIX="$(STAGING_DIR)/usr" -C $(@D) install
endef

define V4L2CPP_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/libv4l2wrapper.so $(TARGET_DIR)/usr/lib/libv4l2wrapper.so
endef

$(eval $(generic-package))
