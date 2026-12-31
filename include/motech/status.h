#ifndef MOTECH_STATUS_H
#define MOTECH_STATUS_H

/**
 * @module Status codes shared by every fallible MoTech call, which a caller MUST check before it
 * reads an output.
 */

/**
 * Every fallible MoTech call returns an int: 0 on success, a negative code on failure.
 * @behavior Names the failure of a call: zero is success and each negative value is one cause.
 * @invariant MOTECH_OK is 0 and every error code is negative, so a plain sign test finds failure.
 */
typedef enum MoTechStatus {
    MOTECH_OK = 0,
    MOTECH_ERR_INVALID = -1,
    MOTECH_ERR_NOT_FOUND = -2,
    MOTECH_ERR_EXISTS = -3,
    MOTECH_ERR_NOMEM = -4,
    MOTECH_ERR_IO = -5,
    MOTECH_ERR_UNSUPPORTED = -6,
    MOTECH_ERR_VERSION = -7,
    MOTECH_ERR_FORMAT = -8,
    MOTECH_ERR_FULL = -9,
    MOTECH_ERR_READONLY = -10,
    MOTECH_ERR_CONTRACT = -11, /* a mandatory callback or core contract is missing or broken */
    MOTECH_ERR_CONSOLE = -12   /* the demanded console is missing or incomplete */
} MoTechStatus;

/**
 * Names a status code.
 * @behavior Returns the printable name of a status code.
 * @invariant The result is a read only string and the status is not changed.
 */
[[nodiscard]] const char *motech_status_name(int status);

#endif
