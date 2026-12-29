#ifndef WIKIPEDIA_FETCH_H
#define WIKIPEDIA_FETCH_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Fetch the S&P 500 companies from the table in wikipedia's "List of S&P 500
 * companies", with the introduction of each one's article as its description,
 * and sync them into the database.
 *
 * NOTE: Wikipedia's text is licensed CC BY-SA 4.0, so whatever shows it has to
 * credit the article it came from.
 */
int fetch_sp500_companies(void);
#ifdef __cplusplus
}
#endif

#endif
