#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cjson/cJSON.h>

#include "devpost/src/parse_html.h"
#include "flush.h"

/*
 * Cut the next table cell out of [*at, end) as the text it renders as, and
 * move *at past it. Returns NULL when there is none left.
 */
static char *next_cell(const char **at, const char *end) {
  char *cell = dp_parse_between(*at, end, "<td>", "</td>", at);
  if (cell != NULL) {
    char *footnote = strstr(cell, "<sup"); // the [1] after "Virginia"
    if (footnote != NULL) {
      *footnote = '\0';
    }
    dp_parse_text(cell);
  }
  return cell;
}

/*
 * Load(flush) the table of S&P 500 companies in resp into the companies list.
 *
 * A row of the table, one cell a line:
 *
 *   <tr>
 *   <td><a href="https://www.nyse.com/quote/XNYS:MMM">MMM</a></td>
 *   <td><a href="/wiki/3M" title="3M">3M</a></td>
 *   <td>Industrials</td>
 *   <td>Industrial Conglomerates</td>
 *   <td><a href="/wiki/Saint_Paul,_Minnesota" ...>Saint Paul, Minnesota</a></td>
 *   <td>1957-03-04</td>
 *   <td>0000066740</td>
 *   <td>1902</td></tr>
 */
int wp_flush_sp500_table(const Response *resp, Companies **companies) {
  cJSON *raw = cJSON_Parse(resp->data);
  cJSON *text = cJSON_GetObjectItem(cJSON_GetObjectItem(raw, "parse"), "text");
  const char *table =
      cJSON_IsString(text) ? strstr(text->valuestring, "id=\"constituents\"")
                           : NULL;
  if (table == NULL) {
    fprintf(stderr, "wp_flush_sp500_table: response has no table\n");
    cJSON_Delete(raw);
    return 1;
  }
  const char *table_end = strstr(table, "</table>");
  if (table_end == NULL) {
    table_end = table + strlen(table);
  }

  // The first row is the headings
  const char *row = strstr(table + 1, "<tr>");
  row = row != NULL ? strstr(row + 1, "<tr>") : NULL;

  while (row != NULL && row < table_end) {
    const char *row_end = strstr(row, "</tr>");
    if (row_end == NULL) {
      break;
    }

    // The company's is the first link with a title, the symbol's has none
    char *article = dp_parse_between(row, row_end, "title=\"", "\"", NULL);
    if (article != NULL) {
      dp_parse_text(article); // "AT&amp;T" to "AT&T"

      const char *at = row;
      Companies *company = (Companies *)calloc(1, sizeof(Companies));
      company->article = article;
      company->symbol = next_cell(&at, row_end);
      free(next_cell(&at, row_end)); // name, the article's title serves as it
      company->sector = next_cell(&at, row_end);
      company->industry = next_cell(&at, row_end);
      company->headquarters = next_cell(&at, row_end);
      free(next_cell(&at, row_end)); // date added to the index
      free(next_cell(&at, row_end)); // CIK, its number at the SEC
      company->founded = next_cell(&at, row_end);

      *companies = company;
      companies = &company->next;
    }
    row = strstr(row_end, "<tr>");
  }

  cJSON_Delete(raw);
  return 0;
}

/*
 * Load(flush) the article introductions in resp into the desc of the companies
 * they belong to
 */
int wp_flush_introductions(const Response *resp, Companies *companies) {
  cJSON *raw = cJSON_Parse(resp->data);
  cJSON *query = cJSON_GetObjectItem(raw, "query");
  cJSON *pages = cJSON_GetObjectItem(query, "pages");
  if (!cJSON_IsArray(pages)) {
    fprintf(stderr, "wp_flush_introductions: response has no pages\n");
    cJSON_Delete(raw);
    return 1;
  }

  // An article that was renamed is answered under its new title:
  // {"from": "Google Inc", "to": "Google"}
  cJSON *redirect = NULL;
  cJSON_ArrayForEach(redirect, cJSON_GetObjectItem(query, "redirects")) {
    cJSON *from = cJSON_GetObjectItem(redirect, "from");
    cJSON *to = cJSON_GetObjectItem(redirect, "to");
    if (!cJSON_IsString(from) || !cJSON_IsString(to)) {
      continue;
    }
    for (Companies *cur = companies; cur != NULL; cur = cur->next) {
      if (strcmp(cur->article, from->valuestring) == 0) {
        free(cur->article);
        cur->article = strdup(to->valuestring);
      }
    }
  }

  // {"title": "3M", "extract": "The 3M Company (originally the ..."}
  cJSON *page = NULL;
  cJSON_ArrayForEach(page, pages) {
    cJSON *title = cJSON_GetObjectItem(page, "title");
    cJSON *extract = cJSON_GetObjectItem(page, "extract");
    if (!cJSON_IsString(title) || !cJSON_IsString(extract)) {
      continue;
    }
    for (Companies *cur = companies; cur != NULL; cur = cur->next) {
      if (cur->desc == NULL && strcmp(cur->article, title->valuestring) == 0) {
        cur->desc = strdup(extract->valuestring);
      }
    }
  }

  cJSON_Delete(raw);
  return 0;
}
