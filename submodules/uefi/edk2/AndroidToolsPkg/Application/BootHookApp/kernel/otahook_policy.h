#ifndef OTAHOOK_POLICY_H
#define OTAHOOK_POLICY_H

#include <linux/cred.h>

const struct cred *otahook_prepare_cred(void);

#endif
