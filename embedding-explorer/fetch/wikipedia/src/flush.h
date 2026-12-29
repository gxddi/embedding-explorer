#ifndef WP_FLUSH_H
#define WP_FLUSH_H

#include "devpost/src/types.h" // Response
#include "types.h"

/*
 * Load(flush) the table of S&P 500 companies in resp into the companies list
 */
int wp_flush_sp500_table(const Response *resp, Companies **companies);

/*
 * Load(flush) the article introductions in resp into the desc of the companies
 * they belong to
 */
int wp_flush_introductions(const Response *resp, Companies *companies);

#endif
