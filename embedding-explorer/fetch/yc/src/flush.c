#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cjson/cJSON.h>

#include "flush.h"

/*
 * Copy out one of a company's strings, or NULL when it has none
 */
static char *string_of(const cJSON *item, const char *key) {
  const cJSON *value = cJSON_GetObjectItem(item, key);
  return cJSON_IsString(value) ? strdup(value->valuestring) : NULL;
}

/*
 * Load(flush) the companies in resp into the companies list.
 *
 * The response is one array, and each company in it looks like this, along with
 * some fields that are not used:
 *
 *   {"id": 5, "slug": "circuithub", "name": "CircuitHub",
 *    "one_liner": "On-Demand Electronics Manufacturing",
 *    "long_description": "CircuitHub offers on-demand electronics ...",
 *    "batch": "Winter 2012", "status": "Active", "industry": "Industrials"}
 */
int yc_flush_companies(const Response *resp, Companies **companies) {
  cJSON *items = cJSON_Parse(resp->data);
  if (!cJSON_IsArray(items)) {
    fprintf(stderr, "yc_flush_companies: response is not a list\n");
    cJSON_Delete(items);
    return 1;
  }

  cJSON *item = NULL;
  cJSON_ArrayForEach(item, items) {
    cJSON *id = cJSON_GetObjectItem(item, "id");
    char *slug = string_of(item, "slug");
    if (!cJSON_IsNumber(id) || slug == NULL) {
      free(slug);
      continue;
    }

    Companies *company = (Companies *)malloc(sizeof(Companies));
    company->id = (long)id->valuedouble;
    company->slug = slug;
    company->name = string_of(item, "name");
    company->tagline = string_of(item, "one_liner");
    company->description = string_of(item, "long_description");
    company->batch = string_of(item, "batch");
    company->status = string_of(item, "status");
    company->industry = string_of(item, "industry");
    company->next = NULL;

    *companies = company;
    companies = &company->next;
  }

  cJSON_Delete(items);
  return 0;
}
