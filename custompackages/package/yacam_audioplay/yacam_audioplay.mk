################################################################################
#
# yacam_audioplay
#
################################################################################

YACAM_AUDIOPLAY_VERSION = 1.0
YACAM_AUDIOPLAY_SITE = $(TOPDIR)/package/yacam_audioplay/src
YACAM_AUDIOPLAY_SITE_METHOD = local

define YACAM_AUDIOPLAY_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wextra \
		$(@D)/audioplay.c -o $(@D)/audioplay $(TARGET_LDFLAGS) -lm
endef

define YACAM_AUDIOPLAY_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/audioplay $(TARGET_DIR)/usr/bin/audioplay
endef

$(eval $(generic-package))
