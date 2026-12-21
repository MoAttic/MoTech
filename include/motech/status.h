#ifndef MOTECH_STATUS_H
#define MOTECH_STATUS_H

#ifdef __cplusplus
#define MOTECH_EXTERN_C_BEGIN extern "C" {
#define MOTECH_EXTERN_C_END }
#else
#define MOTECH_EXTERN_C_BEGIN
#define MOTECH_EXTERN_C_END
#endif

MOTECH_EXTERN_C_BEGIN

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
    MOTECH_ERR_READONLY = -10
} MoTechStatus;

const char *motech_status_name(int status);

MOTECH_EXTERN_C_END

#endif
