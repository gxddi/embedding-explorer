#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <curl/curl.h>

#include "devpost/src/call.h"
#include "flush.h"
#include "sync.h"

// Refer to the MediaWiki API: https://www.mediawiki.org/wiki/API:Main_page
#define WP_API "https://en.wikipedia.org/w/api.php?format=json&formatversion=2"
#define WP_SP500                                                               \
  WP_API "&action=parse&prop=text&section=1&page=List_of_S%26P_500_companies"
#define WP_INTRODUCTIONS                                                       \
  WP_API "&action=query&prop=extracts&exintro=1&explaintext=1&redirects=1"     \
         "&exlimit=20&titles="

// The API gives at most 20 introductions per request
#define WP_PER_REQUEST 20

// It answers 429 once requests come too fast, one every 6 seconds
// is slow enough. The S&P 500 takes 27 requests, so about 3 minutes.
#define WP_DELAY_SECONDS 6

/*
 * Fetch from the API, treating an HTTP error as a failure too
 */
static int call_wikipedia(const char *link, Response *resp) {
  long status = 0;
  sleep(WP_DELAY_SECONDS);
  if (dp_call_url(link, resp, &status)) {
    return 1;
  }
  if (status < 200 || status >= 300) {
    fprintf(stderr,
            "fetch/wikipedia/src/fetch.c (call_wikipedia): %s returned HTTP "
            "%ld\n",
            link, status);
    dp_types_free_response(resp);
    return 1;
  }
  return 0;
}

/*
 * Fetch the introduction of every company's article, 20 articles at a time
 */
static int fetch_introductions(Companies *companies) {
  Companies *cur = companies;
  while (cur != NULL) {

    // Join the next 20 titles with "|", as in &titles=3M|A.%20O.%20Smith
    char link[8192] = WP_INTRODUCTIONS;
    for (int i = 0; i < WP_PER_REQUEST && cur != NULL; i++, cur = cur->next) {
      char *title = curl_easy_escape(NULL, cur->article, 0);
      size_t used = strlen(link);
      snprintf(link + used, sizeof(link) - used, "%s%s", i ? "%7C" : "", title);
      curl_free(title);
    }

    Response resp;
    if (call_wikipedia(link, &resp)) {
      return 1;
    }
    int result = wp_flush_introductions(&resp, companies);
    dp_types_free_response(&resp);
    if (result) {
      return 1;
    }
  }
  return 0;
}

/*
 * Fetch the S&P 500, from the table that lists it
 */
int fetch_sp500_companies(void) {
  Response resp;
  Companies *companies = NULL;

  if (call_wikipedia(WP_SP500, &resp)) {
    return 1;
  }
  int result = wp_flush_sp500_table(&resp, &companies);
  dp_types_free_response(&resp);

  if (!result) result = fetch_introductions(companies);
  if (!result) result = wp_sync_companies(companies);
  wp_types_free_companies(companies);
  return result;
}
