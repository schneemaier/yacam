################################################################################
#
# yacam-envsubst
#
################################################################################

YACAM_ENVSUBST_VERSION = 1.0
YACAM_ENVSUBST_SITE = $(YACAM_ENVSUBST_PKGDIR)/src
YACAM_ENVSUBST_SITE_METHOD = local

define YACAM_ENVSUBST_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wextra \
		$(@D)/envsubst.c -o $(@D)/envsubst $(TARGET_LDFLAGS)
endef

define YACAM_ENVSUBST_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/envsubst $(TARGET_DIR)/usr/bin/envsubst
endef

$(eval $(generic-package))
