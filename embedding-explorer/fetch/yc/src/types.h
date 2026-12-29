#ifndef YC_TYPES_H
#define YC_TYPES_H

// Companies linked list
typedef struct Companies {
  long id;           // id from YC
  char *slug;        // ycombinator.com/companies/<slug>
  char *name;        // ex: Airbnb
  char *tagline;     // One line
  char *description; // A few paragraphs, sometimes empty
  char *batch;       // ex: Winter 2009
  char *status;      // ex: Active, Inactive, Acquired, Public
  char *industry;    // ex: Consumer
  struct Companies *next;
} Companies;

// Free companies
void yc_types_free_companies(Companies *head);

#endif
