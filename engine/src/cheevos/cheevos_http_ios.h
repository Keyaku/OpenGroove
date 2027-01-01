/* cheevos_http_ios.h — one HTTPS request through iOS's NSURLSession, for cheevos_http.c. */
#ifndef BUST_CHEEVOS_HTTP_IOS_H
#define BUST_CHEEVOS_HTTP_IOS_H

#include <stddef.h>

/* A GET of `url`, or a POST of `post` with `content_type`, on the caller's thread, which waits for the answer (30 s at the
 * most). The HTTP status, its body in a block of its own (ended by a 0, freed by the caller); 0 and no body when no answer
 * came, or one longer than `max`. */
int bust_ios_http_request(char const *url, char const *post, char const *content_type, char const *user_agent, size_t max, char **body, size_t *size);

#endif
