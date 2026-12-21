#ifndef MOTECH_STATUS_H
#define MOTECH_STATUS_H

/* Every fallible MoTech call returns an int: 0 on success, a negative code on failure. */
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
    MOTECH_ERR_CONTRACT = -11, /* a mandatory callback or core contract is missing */
    MOTECH_ERR_CONSOLE = -12   /* the demanded console is missing or incomplete */
} MoTechStatus;

[[nodiscard]] const char *motech_status_name(int status);

#endif
