################################################################################
#
# v4l2rtspserver
#
################################################################################

V4L2RTSPSERVER_VERSION = 59080a47ffab24f2384c3a8147d12bf3474b0367
V4L2RTSPSERVER_SITE = https://github.com/schneemaier/v4l2rtspserver.git
V4L2RTSPSERVER_SITE_METHOD = git
V4L2RTSPSERVER_LICENSE = Unlicense
V4L2RTSPSERVER_LICENSE_FILES = LICENSE
V4L2RTSPSERVER_DEPENDENCIES = live555-legacy v4l2cpp lame

V4L2RTSPSERVER_CXXFLAGS = $(TARGET_CFLAGS) -std=gnu++11 -DVERSION=1

ifeq ($(BR2_ENABLE_LOCALE),)
V4L2RTSPSERVER_CXXFLAGS += -DLOCALE_NOT_USED
endif

ifeq ($(BR2_PACKAGE_ALSA_LIB),y)
V4L2RTSPSERVER_DEPENDENCIES += alsa-lib
V4L2RTSPSERVER_OPTS += HAVE_ALSA=1
endif

define V4L2RTSPSERVER_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) CC="$(TARGET_CC)" CXX="$(TARGET_CXX)" \
		EXTRA_CXXFLAGS="$(V4L2RTSPSERVER_CXXFLAGS)" \
		PREFIX="$(STAGING_DIR)/usr" $(V4L2RTSPSERVER_OPTS) -C $(@D) all
endef

define V4L2RTSPSERVER_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) DESTDIR="$(TARGET_DIR)/usr/bin" -C $(@D) install
endef

$(eval $(generic-package))
