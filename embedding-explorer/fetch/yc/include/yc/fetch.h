#ifndef YC_FETCH_H
#define YC_FETCH_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Fetch every company in Y Combinator's directory and sync them into the
 * database.
 *
 * NOTE: YC has no public API. yc-oss copies its directory into one JSON file
 * every day: https://github.com/yc-oss/api
 */
int fetch_yc_companies(void);
#ifdef __cplusplus
}
#endif

#endif
