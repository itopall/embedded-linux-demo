################################################################################
#
# thermguardd
#
################################################################################

THERMGUARDD_VERSION = 1.0
THERMGUARDD_SITE = $(BR2_EXTERNAL_THERMGUARD_PATH)/../daemon
THERMGUARDD_SITE_METHOD = local
THERMGUARDD_LICENSE = MIT
THERMGUARDD_DEPENDENCIES = host-pkgconf mosquitto

define THERMGUARDD_USERS
	thermguardd -1 thermguardd -1 * - - - Thermal guard reporter
endef

define THERMGUARDD_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(THERMGUARDD_PKGDIR)/S60thermguardd \
		$(TARGET_DIR)/etc/init.d/S60thermguardd
endef

$(eval $(cmake-package))
