################################################################################
#
# thermguard
#
################################################################################

THERMGUARD_VERSION = 1.0
THERMGUARD_SITE = $(BR2_EXTERNAL_THERMGUARD_PATH)/../driver
THERMGUARD_SITE_METHOD = local
THERMGUARD_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
