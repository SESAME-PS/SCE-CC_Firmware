/*
 * fw_version.h
 *
 * The version number of the firmware: X.YZ, for example 0.31. This is the only
 * place where it is set. Documents_Tools/scripts/make_image.py reads it from here.
 *
 * Each merge that changes the firmware adds 1 to the last digit (0.31 -> 0.32,
 * 0.39 -> 0.40). The user decides a larger step. Versions 0.2 and 0.3 had one
 * digit after the point.
 *
 * Change the version at the merge into master, and write it in CHANGELOG.md.
 */

#ifndef FW_VERSION_H_
#define FW_VERSION_H_

#define FW_VERSION_MAJOR    0   /* X */
#define FW_VERSION_MINOR    3   /* Y, one digit */
#define FW_VERSION_PATCH    2   /* Z, one digit */

/* The two digits after the point as one number, 0 to 99 */
#define FW_VERSION_YZ       ((FW_VERSION_MINOR * 10) + FW_VERSION_PATCH)

/* high byte = X, low byte = YZ (0.31 = 0x001F): the update image and the
 * discovery. The codes of 0.2 and 0.3 were 0x0002 and 0x0003. */
#define FW_VERSION_CODE     ((FW_VERSION_MAJOR << 8) | FW_VERSION_YZ)

/* For the register FIRMWARE_VERSION: 0.31 for version 0.31 */
#define FW_VERSION_FLOAT    ((float)FW_VERSION_MAJOR + ((float)FW_VERSION_YZ / 100.0f))

#define FW_VERSION_STR_(x)  #x
#define FW_VERSION_STR(x)   FW_VERSION_STR_(x)
#define FW_VERSION_TEXT     FW_VERSION_STR(FW_VERSION_MAJOR) "." FW_VERSION_STR(FW_VERSION_MINOR) FW_VERSION_STR(FW_VERSION_PATCH)

_Static_assert((FW_VERSION_MAJOR <= 255) && (FW_VERSION_MINOR <= 9) && (FW_VERSION_PATCH <= 9), "the version does not fit in its fields");

#endif /* FW_VERSION_H_ */
