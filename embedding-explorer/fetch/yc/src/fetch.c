#include <stdio.h>

#include "devpost/src/call.h"
#include "flush.h"
#include "sync.h"

// All companies in one JSON file, updated daily
#define YC_COMPANIES "https://yc-oss.github.io/api/companies/all.json"

/*
 * Fetch all YC companies and sync them into the database
 */
int fetch_yc_companies(void) {
  Companies *companies = NULL; // Head to linked list of companies
  Response resp;               // response body buffer
  long status = 0;             // HTTP status of the request

  // Perform request
  if (dp_call_url(YC_COMPANIES, &resp, &status)) {
    return 1;
  }
  if (status < 200 || status >= 300) {
    fprintf(stderr,
            "fetch/yc/src/fetch.c (fetch_yc_companies): returned HTTP %ld\n",
            status);
    dp_types_free_response(&resp);
    return 1;
  }

  // Flush response into companies
  int result = yc_flush_companies(&resp, &companies);
  dp_types_free_response(&resp);

  // Sync companies with database
  if (!result) result = yc_sync_companies(companies);
  yc_types_free_companies(companies);
  return result;
}
