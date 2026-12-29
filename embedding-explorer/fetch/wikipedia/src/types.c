#include <stdlib.h>

#include "types.h"

void wp_types_free_companies(Companies *head) {
  while (head != NULL) {
    Companies *next = head->next;
    free(head->symbol);
    free(head->sector);
    free(head->industry);
    free(head->headquarters);
    free(head->founded);
    free(head->article);
    free(head->desc);
    free(head);
    head = next;
  }
}
