#ifndef WP_TYPES_H
#define WP_TYPES_H

// Companies linked list
typedef struct Companies {
  char *symbol;       // ex: MMM
  char *sector;       // ex: Industrials
  char *industry;     // ex: Industrial Conglomerates
  char *headquarters; // ex: Saint Paul, Minnesota
  char *founded;      // ex: 1902, 2013 (1888)
  char *article;      // Article title, ex: Lowe's
  char *desc;         // Article introduction
  struct Companies *next;
} Companies;

// Free companies
void wp_types_free_companies(Companies *head);

#endif
