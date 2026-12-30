################################################################################
#
# live555-legacy
#
################################################################################

LIVE555_LEGACY_VERSION = 2016.01.29
LIVE555_LEGACY_SOURCE = live.$(LIVE555_LEGACY_VERSION).tar.gz
LIVE555_LEGACY_SITE = https://sources.buildroot.net/live555
LIVE555_LEGACY_LICENSE = LGPL-2.1+
LIVE555_LEGACY_LICENSE_FILES = COPYING
LIVE555_LEGACY_INSTALL_STAGING = YES

LIVE555_LEGACY_CFLAGS = $(TARGET_CFLAGS) -DALLOW_RTSP_SERVER_PORT_REUSE=1 -fPIC
LIVE555_LEGACY_CXXFLAGS = $(LIVE555_LEGACY_CFLAGS) -std=gnu++11

ifeq ($(BR2_ENABLE_LOCALE),)
LIVE555_LEGACY_CFLAGS += -DLOCALE_NOT_USED
LIVE555_LEGACY_CXXFLAGS += -DLOCALE_NOT_USED
endif

ifeq ($(BR2_STATIC_LIBS),y)
LIVE555_LEGACY_CONFIG_TARGET = linux
LIVE555_LEGACY_LIBRARY_LINK = $(TARGET_AR) cr
else
LIVE555_LEGACY_CONFIG_TARGET = linux-with-shared-libraries
LIVE555_LEGACY_LIBRARY_LINK = $(TARGET_CC) -o
endif

define LIVE555_LEGACY_CONFIGURE_CMDS
	echo 'COMPILE_OPTS = $$(INCLUDES) -I. -DSOCKLEN_T=socklen_t $(LIVE555_LEGACY_CFLAGS)' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	echo 'C_COMPILER = $(TARGET_CC)' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	echo 'CPLUSPLUS_COMPILER = $(TARGET_CXX) -std=gnu++11' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	echo 'LINK = $(TARGET_CXX) -o' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	echo 'LINK_OPTS = -L. $(TARGET_LDFLAGS)' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	echo 'PREFIX = /usr' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	# Must have a trailing space in LIBRARY_LINK, otherwise static link fails
	echo 'LIBRARY_LINK = $(LIVE555_LEGACY_LIBRARY_LINK) ' >> $(@D)/config.$(LIVE555_LEGACY_CONFIG_TARGET)
	(cd $(@D) && ./genMakefiles $(LIVE555_LEGACY_CONFIG_TARGET))
endef

define LIVE555_LEGACY_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) all
endef

define LIVE555_LEGACY_INSTALL_STAGING_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) DESTDIR=$(STAGING_DIR) PREFIX=/usr -C $(@D) install
endef

define LIVE555_LEGACY_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) DESTDIR=$(TARGET_DIR) PREFIX=/usr -C $(@D) install
	rm -f $(TARGET_DIR)/usr/bin/live555MediaServer $(TARGET_DIR)/usr/bin/live555ProxyServer
endef

$(eval $(generic-package))
