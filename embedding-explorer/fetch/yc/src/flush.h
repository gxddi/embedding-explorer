#ifndef YC_FLUSH_H
#define YC_FLUSH_H

#include "devpost/src/types.h" // Response
#include "types.h"

/*
 * Load(flush) the companies in resp into the companies list
 */
int yc_flush_companies(const Response *resp, Companies **companies);

#endif
