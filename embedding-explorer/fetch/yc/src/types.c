#include <stdlib.h>

#include "types.h"

void yc_types_free_companies(Companies *head) {
  while (head != NULL) {
    Companies *next = head->next;
    free(head->slug);
    free(head->name);
    free(head->tagline);
    free(head->description);
    free(head->batch);
    free(head->status);
    free(head->industry);
    free(head);
    head = next;
  }
}
