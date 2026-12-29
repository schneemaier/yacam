################################################################################
#
# yacam-mjpg-streamer
#
################################################################################

YACAM_MJPG_STREAMER_VERSION = f13ef482835657778486a0a1d7172116dd29d695
YACAM_MJPG_STREAMER_SITE = https://github.com/schneemaier/mjpg-streamer.git
YACAM_MJPG_STREAMER_SITE_METHOD = git
YACAM_MJPG_STREAMER_DEPENDENCIES = jpeg
YACAM_MJPG_STREAMER_SUBDIR = mjpg-streamer-experimental
YACAM_MJPG_STREAMER_CONF_OPTS = -DCMAKE_POLICY_VERSION_MINIMUM=3.5

define YACAM_MJPG_STREAMER_TARGET_CLEANUP
	rm -rf $(TARGET_DIR)/usr/share/mjpg-streamer/www
	rm -rf $(TARGET_DIR)/usr/lib/mjpg-streamer/input_file.so
	rm -rf $(TARGET_DIR)/usr/lib/mjpg-streamer/input_http.so
	rm -rf $(TARGET_DIR)/usr/lib/mjpg-streamer/input_uvc.so
	rm -rf $(TARGET_DIR)/usr/lib/mjpg-streamer/output_file.so
	rm -rf $(TARGET_DIR)/usr/lib/mjpg-streamer/output_rtsp.so
	rm -rf $(TARGET_DIR)/usr/lib/mjpg-streamer/output_udp.so
endef

YACAM_MJPG_STREAMER_POST_INSTALL_TARGET_HOOKS += YACAM_MJPG_STREAMER_TARGET_CLEANUP

$(eval $(cmake-package))
