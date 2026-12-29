#ifndef WP_TYPES_H
#define WP_TYPES_H

/*
 * The functions here carry a wp_ prefix, the way the devpost ones carry dp_.
 */

// Companies linked list
typedef struct Companies {
  char *symbol;       // "MMM"
  char *sector;       // "Industrials"
  char *industry;     // "Industrial Conglomerates"
  char *headquarters; // "Saint Paul, Minnesota"
  char *founded;      // "1902", but also "2013 (1888)", so not a number
  char *article;      // title of its wikipedia article, "Lowe's"
  char *desc;         // the introduction of that article
  struct Companies *next;
} Companies;

// Free companies
void wp_types_free_companies(Companies *head);

#endif
