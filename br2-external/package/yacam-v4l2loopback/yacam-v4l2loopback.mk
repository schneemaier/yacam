################################################################################
#
# yacam-v4l2loopback
#
################################################################################

YACAM_V4L2LOOPBACK_VERSION = a6d82287eb734588a11c33e7281671c80c9bf6d7
YACAM_V4L2LOOPBACK_SITE = https://github.com/umlaeute/v4l2loopback.git
YACAM_V4L2LOOPBACK_SITE_METHOD = git
YACAM_V4L2LOOPBACK_LICENSE = GPL-2.0+
YACAM_V4L2LOOPBACK_LICENSE_FILES = COPYING

$(eval $(kernel-module))
$(eval $(generic-package))
