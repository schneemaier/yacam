include $(sort $(wildcard $(BR2_EXTERNAL_YACAM_PATH)/package/*/*.mk))

# Generate embedded initramfs cpio before building the Linux kernel
define YACAM_LINUX_PRE_BUILD_HOOK
	BASE_DIR="$(BASE_DIR)" BINARIES_DIR="$(BINARIES_DIR)" /src/buildscripts/linux_prebuild_hook.sh
endef
LINUX_PRE_BUILD_HOOKS += YACAM_LINUX_PRE_BUILD_HOOK
