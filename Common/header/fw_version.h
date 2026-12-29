/*
 * fw_version.h
 *
 * The version number of the firmware: major.minor. This is the only place
 * where it is set. Documents_Tools/scripts/make_image.py reads it from here.
 *
 *  - major + 1 (and minor = 0): an old client, script or stored parameter set
 *    does not work without a change.
 *  - minor + 1: each other merge that changes the firmware.
 *
 * Change the version at the merge into master, and write it in CHANGELOG.md.
 */

#ifndef FW_VERSION_H_
#define FW_VERSION_H_

#define FW_VERSION_MAJOR    0
#define FW_VERSION_MINOR    2

/* high byte = major, low byte = minor: the update image and the discovery */
#define FW_VERSION_CODE     ((FW_VERSION_MAJOR << 8) | FW_VERSION_MINOR)

/* For the register FIRMWARE_VERSION: 0.2 for version 0.2, and 0.12 for version
 * 0.12. Versions 0.1 and 0.10 give the same number; the text and the code are
 * always exact. */
#define FW_VERSION_FLOAT    ((float)FW_VERSION_MAJOR + \
                             ((float)FW_VERSION_MINOR / ((FW_VERSION_MINOR < 10) ? 10.0f : 100.0f)))

#define FW_VERSION_STR_(x)  #x
#define FW_VERSION_STR(x)   FW_VERSION_STR_(x)
#define FW_VERSION_TEXT     FW_VERSION_STR(FW_VERSION_MAJOR) "." FW_VERSION_STR(FW_VERSION_MINOR)

_Static_assert((FW_VERSION_MAJOR <= 255) && (FW_VERSION_MINOR <= 99), "the version does not fit in its fields");

#endif /* FW_VERSION_H_ */
