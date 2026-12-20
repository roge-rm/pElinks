#ifndef PELINKS_PALM_ARM_TLS_H
#define PELINKS_PALM_ARM_TLS_H

#include "transport.h"

Boolean palm_arm_tls_supported(void);
extern const struct palm_secure_ops palm_arm_ops;
extern const struct palm_secure_ops palm_arm_gemini_ops;

#endif
