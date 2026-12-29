#ifndef YC_TYPES_H
#define YC_TYPES_H

/*
 * The functions here carry a yc_ prefix, the way the devpost ones carry dp_.
 */

// Companies linked list
typedef struct Companies {
  long id;           // YC's own
  char *slug;        // ycombinator.com/companies/<slug>
  char *name;        // "Airbnb"
  char *tagline;     // one line
  char *description; // a few paragraphs, empty for some
  char *batch;       // "Winter 2009"
  char *status;      // "Active", "Inactive", "Acquired" or "Public"
  char *industry;    // "Consumer"
  struct Companies *next;
} Companies;

// Free companies
void yc_types_free_companies(Companies *head);

#endif
