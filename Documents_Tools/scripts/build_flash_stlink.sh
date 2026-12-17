#!/bin/bash
# build_flash_stlink.sh : build CM7, then CM4 (Release_Combined), then flash the CM4 hex
# (the CM7 image is in it) with the ST-LINK (flash_stlink.sh).
# For a test build, set the test switch in application_config.h first, and set it back to 0 after.
S=$(dirname "$0")
"$S/build.sh" || exit 1
"$S/flash_stlink.sh"
