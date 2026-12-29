#ifndef WIKIPEDIA_FETCH_H
#define WIKIPEDIA_FETCH_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Fetch S&P 500 companies from Wikipedia and sync them into the database
 *
 * NOTE: Wikipedia's text is CC BY-SA 4.0, link to the article when showing it
 */
int fetch_sp500_companies(void);
#ifdef __cplusplus
}
#endif

#endif
