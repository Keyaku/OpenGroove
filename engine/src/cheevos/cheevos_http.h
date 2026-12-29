/* cheevos_http.h — the HTTPS requests RetroAchievements' client asks for (cheevos.h), made off the main thread.
 *
 * The engine carries no HTTPS client: each system's own is used. Linux loads the system's libcurl when the first request
 * is made (`libcurl.so.4`; none installed: no client, and the feature stays off); Android calls its own HttpURLConnection
 * through the app's BustHttp class (ports/android/java); Windows uses WinHTTP; Apple's systems have none yet.
 * A request is copied and queued to a worker; its answer is taken on the caller's thread and handed to bust_cheevos_answer.
 */
#ifndef BUST_CHEEVOS_HTTP_H
#define BUST_CHEEVOS_HTTP_H

#include "cheevos.h"

typedef struct bust_cheevos_http bust_cheevos_http;

/* NULL when this system has no HTTPS client the engine can use. */
bust_cheevos_http *bust_cheevos_http_open(void);
/* Waits for the requests in flight (each gives up after its timeout), then frees everything. */
void bust_cheevos_http_close(bust_cheevos_http *h);
/* Queues request `id`; a bust_cheevos_send for bust_cheevos_open, with the bust_cheevos_http as `ctx`. A request that cannot be queued
 * is answered as failed (status 0) by the next bust_cheevos_http_pump. */
void bust_cheevos_http_send(void *h, u32 id, bust_cheevos_request const *req);
/* Hands every answer that arrived to `ra` (bust_cheevos_answer); the count handed. */
int bust_cheevos_http_pump(bust_cheevos_http *h, bust_cheevos *ra);

#endif
