################################################################################
#
# lss-light
#
################################################################################

LSS_LIGHT_VERSION = 1.0
LSS_LIGHT_SITE = $(BR2_EXTERNAL_LSS_PATH)/package/lss-light/src
LSS_LIGHT_SITE_METHOD = local
LSS_LIGHT_DEPENDENCIES = host-pkgconf rpi-userland rpi-ws281x

# The dispmanx calls live in libvchostif.so in Buildroot's rpi-userland,
# and bcm_host.pc does not list it: the linker wants it named itself.
define LSS_LIGHT_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -Wall -Wextra \
		`$(PKG_CONFIG_HOST_BINARY) --cflags bcm_host libws2811` \
		-o $(@D)/lss-light $(@D)/lss-light.c \
		$(TARGET_LDFLAGS) \
		`$(PKG_CONFIG_HOST_BINARY) --libs bcm_host libws2811` \
		-lvchostif -lm
	if $(TARGET_READELF) -d $(@D)/lss-light | grep -q libws2811; then \
		echo "lss-light: libws2811 must be linked in, it is not" \
			"in the image" >&2; \
		exit 1; \
	fi
endef

define LSS_LIGHT_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/lss-light $(TARGET_DIR)/usr/bin/lss-light
endef

$(eval $(generic-package))
