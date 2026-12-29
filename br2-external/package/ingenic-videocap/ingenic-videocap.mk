################################################################################
#
# ingenic-videocap
#
################################################################################

# Aligned with ingenic_videocap master HEAD
INGENIC_VIDEOCAP_VERSION = 1e3b2f41d4edda001c4fe79852ec3ae86eeaa202
INGENIC_VIDEOCAP_SITE = https://github.com/schneemaier/ingenic_videocap.git
INGENIC_VIDEOCAP_SITE_METHOD = git
INGENIC_VIDEOCAP_DEPENDENCIES = alsa-lib h264bitstream
INGENIC_VIDEOCAP_CONF_OPTS = -DCMAKE_POLICY_VERSION_MINIMUM=3.5

$(eval $(cmake-package))
