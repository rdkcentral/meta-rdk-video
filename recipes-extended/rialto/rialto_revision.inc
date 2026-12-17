######################################################################
# RIALTO
######################################################################
#
# Rialto provides a solution to implement the AV (audio and video) pipelines of containerised native applications
# and browsers without exposing hardware-specific handles and critical system resources inside the application containers
#
# Please contact DL-Rialto@sky.uk if you want to change this file or in case of problems

RIALTO_SRCREV ?= "b1828fcff4c947335c90580856bd26f6cc1811b7"
RIALTO_BRANCH ?= "NPLB_logs"
RIALTO_VERSION ?= "v1.3.0"
RIALTO_PR ?= "r0"

RIALTO_GSTREAMER_SRCREV ?= "cdbc853e5af074bd5010e97b508d14ec37338d33"
RIALTO_GSTREAMER_BRANCH ?= "NPLB_logs"
RIALTO_GSTREAMER_VERSION ?= "v1.3.0"
RIALTO_GSTREAMER_PR ?= "r0"

RIALTO_OCDM_SRCREV ?= "8a27dad383bea7f5de8a7d1a790ab2eb7d44ca3b"
RIALTO_OCDM_BRANCH ?= "${CMF_GITHUB_MASTER_BRANCH}"
RIALTO_OCDM_VERSION ?= "v1.3.0"
RIALTO_OCDM_PR ?= "r0"
