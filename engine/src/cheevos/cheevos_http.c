/* cheevos_http.c — see cheevos_http.h. */
#include "cheevos_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util/jobs.h"
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

/* One request and its answer, owned by the queue from bust_cheevos_http_send to bust_cheevos_http_pump. */
typedef struct {
	bust_cheevos_http *http;
	u32 id;
	char *url, *post, *content_type, *user_agent;
	bust_cheevos_http_file *file_done;   /* a file's (bust_cheevos_http_fetch), `id` its tag; NULL: the client's request */
	void *file_ctx;
	int status;      /* the HTTP status; 0 when no answer came */
	char *body;
	size_t size, room;
} ra_call;

enum { RA_HTTP_THREADS = 2, RA_HTTP_FAILED = 16, RA_HTTP_BODY_MAX = 8 << 20 };

/* The system's client this build uses; none when RetroAchievements is left out of it (BUST_CHEEVOS). */
#define RA_CLIENT_NONE 0
#define RA_CLIENT_CURL 1
#define RA_CLIENT_WINHTTP 2
#define RA_CLIENT_ANDROID 3
#define RA_CLIENT_IOS 4
#if !defined(BUST_CHEEVOS)
#define RA_CLIENT RA_CLIENT_NONE
#elif defined(__ANDROID__)
#define RA_CLIENT RA_CLIENT_ANDROID
#elif defined(__APPLE__) && TARGET_OS_IPHONE
#define RA_CLIENT RA_CLIENT_IOS
#elif defined(__linux__) || defined(__APPLE__)
#define RA_CLIENT RA_CLIENT_CURL
#elif defined(_WIN32)
#define RA_CLIENT RA_CLIENT_WINHTTP
#else
#define RA_CLIENT RA_CLIENT_NONE
#endif

#if RA_CLIENT == RA_CLIENT_CURL
#include <dlfcn.h>

/* libcurl's easy interface by its stable numbers (curl/curl.h): loaded at run time, so nothing links against it. */
enum {
	CURLOPT_WRITEDATA = 10001, CURLOPT_URL = 10002, CURLOPT_TIMEOUT = 13, CURLOPT_POSTFIELDS = 10015,
	CURLOPT_USERAGENT = 10018, CURLOPT_HTTPHEADER = 10023, CURLOPT_POSTFIELDSIZE = 60, CURLOPT_CONNECTTIMEOUT = 78,
	CURLOPT_NOSIGNAL = 99, CURLOPT_WRITEFUNCTION = 20011,
	CURLINFO_RESPONSE_CODE = 0x200002, CURL_GLOBAL_DEFAULT = 3,
};
typedef struct {
	void *lib;
	int (*global_init)(long);
	void *(*easy_init)(void);
	int (*easy_setopt)(void *, int, ...);
	int (*easy_perform)(void *);
	int (*easy_getinfo)(void *, int, ...);
	void (*easy_cleanup)(void *);
	void *(*slist_append)(void *, char const *);
	void (*slist_free_all)(void *);
} ra_curl;
#elif RA_CLIENT == RA_CLIENT_WINHTTP
#include <windows.h>
#include <winhttp.h>
#elif RA_CLIENT == RA_CLIENT_ANDROID
#include <jni.h>
#include <SDL3/SDL.h>

#include "../util/android_jni.h"
#elif RA_CLIENT == RA_CLIENT_IOS
#include "cheevos_http_ios.h"
#endif

struct bust_cheevos_http {
	bust_jobs *jobs;
	u32 failed[RA_HTTP_FAILED];   /* the requests that could not be queued */
	int failed_count;
#if RA_CLIENT == RA_CLIENT_CURL
	ra_curl curl;
#elif RA_CLIENT == RA_CLIENT_ANDROID
	jclass java_class;          /* BustHttp, a global reference */
	jmethodID java_request;
#endif
};

static void call_free(void *const work)
{
	ra_call *const c = work;
	if (c) {
		free(c->url);
		free(c->post);
		free(c->content_type);
		free(c->user_agent);
		free(c->body);
		free(c);
	}
}

static char *copy(char const *const text)
{
	if (!text) {
		return NULL;
	}
	size_t const n = strlen(text) + 1;
	char *const out = malloc(n);
	if (out) {
		memcpy(out, text, n);
	}
	return out;
}

#if RA_CLIENT == RA_CLIENT_CURL
static bool curl_load(ra_curl *const c)
{
#ifdef __APPLE__
	char const *const system_copy = "/usr/lib/libcurl.4.dylib";   /* macOS's own; no file there since 11, the loader has it */
#else
	char const *const system_copy = "libcurl.so.4";   /* the name the library has carried since 2006 */
#endif
	char const *const name = getenv("BUST_LIBCURL");   /* an override for a build's own copy */
	c->lib = dlopen(name && *name ? name : system_copy, RTLD_NOW | RTLD_LOCAL);
	if (!c->lib) {
		return false;
	}
	c->global_init = (int (*)(long))dlsym(c->lib, "curl_global_init");
	c->easy_init = (void *(*)(void))dlsym(c->lib, "curl_easy_init");
	c->easy_setopt = (int (*)(void *, int, ...))dlsym(c->lib, "curl_easy_setopt");
	c->easy_perform = (int (*)(void *))dlsym(c->lib, "curl_easy_perform");
	c->easy_getinfo = (int (*)(void *, int, ...))dlsym(c->lib, "curl_easy_getinfo");
	c->easy_cleanup = (void (*)(void *))dlsym(c->lib, "curl_easy_cleanup");
	c->slist_append = (void *(*)(void *, char const *))dlsym(c->lib, "curl_slist_append");
	c->slist_free_all = (void (*)(void *))dlsym(c->lib, "curl_slist_free_all");
	if (!c->global_init || !c->easy_init || !c->easy_setopt || !c->easy_perform || !c->easy_getinfo || !c->easy_cleanup
		|| !c->slist_append || !c->slist_free_all || c->global_init(CURL_GLOBAL_DEFAULT) != 0) {
		dlclose(c->lib);
		c->lib = NULL;
		return false;
	}
	return true;
}

static size_t curl_write(char *const data, size_t const size, size_t const count, void *const user)
{
	ra_call *const c = user;
	size_t const n = size * count;
	if (c->size + n > RA_HTTP_BODY_MAX) {
		return 0;
	}
	if (c->size + n + 1 > c->room) {
		size_t const room = (c->size + n + 1) * 2;
		char *const grown = realloc(c->body, room);
		if (!grown) {
			return 0;
		}
		c->body = grown;
		c->room = room;
	}
	memcpy(c->body + c->size, data, n);
	c->size += n;
	c->body[c->size] = 0;
	return n;
}

static void call_run(void *const work)
{
	ra_call *const c = work;
	ra_curl const *const curl = &c->http->curl;
	void *const easy = curl->easy_init();
	if (!easy) {
		return;
	}
	void *headers = NULL;
	curl->easy_setopt(easy, CURLOPT_URL, c->url);
	curl->easy_setopt(easy, CURLOPT_USERAGENT, c->user_agent);
	curl->easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
	curl->easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 10L);
	curl->easy_setopt(easy, CURLOPT_TIMEOUT, 30L);
	curl->easy_setopt(easy, CURLOPT_WRITEFUNCTION, curl_write);
	curl->easy_setopt(easy, CURLOPT_WRITEDATA, c);
	if (c->post) {
		curl->easy_setopt(easy, CURLOPT_POSTFIELDS, c->post);
		curl->easy_setopt(easy, CURLOPT_POSTFIELDSIZE, (long)strlen(c->post));
		if (c->content_type) {
			char line[160];
			snprintf(line, sizeof(line), "Content-Type: %s", c->content_type);
			headers = curl->slist_append(NULL, line);
			curl->easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
		}
	}
	if (curl->easy_perform(easy) == 0) {
		long status = 0;
		curl->easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
		c->status = (int)status;
	} else {
		c->size = 0;
	}
	if (headers) {
		curl->slist_free_all(headers);
	}
	curl->easy_cleanup(easy);
}

static bool client_load(bust_cheevos_http *const h)
{
	return curl_load(&h->curl);
}
#elif RA_CLIENT == RA_CLIENT_ANDROID
/* BustHttp.request (ports/android/java): the system's HttpURLConnection, on this worker's thread. Its answer is the status in
 * four bytes, most significant first, then the body. */
static void call_run(void *const work)
{
	ra_call *const c = work;
	bust_cheevos_http const *const h = c->http;
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();   /* attaches the worker; SDL detaches it when it ends */
	if (!env || (*env)->PushLocalFrame(env, 8) != 0) {
		return;
	}
	jstring const url = (*env)->NewStringUTF(env, c->url);
	jstring const post = c->post ? (*env)->NewStringUTF(env, c->post) : NULL;
	jstring const type = c->content_type ? (*env)->NewStringUTF(env, c->content_type) : NULL;
	jstring const agent = (*env)->NewStringUTF(env, c->user_agent);
	jbyteArray const got = url && agent && (!c->post || post)
		? (jbyteArray)(*env)->CallStaticObjectMethod(env, h->java_class, h->java_request, url, post, type, agent) : NULL;
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	} else if (got) {
		jsize const n = (*env)->GetArrayLength(env, got);
		if (n >= 4 && (size_t)n - 4 <= RA_HTTP_BODY_MAX && (c->body = malloc((size_t)n - 4 + 1)) != NULL) {
			u8 head[4];
			(*env)->GetByteArrayRegion(env, got, 0, 4, (jbyte *)head);
			(*env)->GetByteArrayRegion(env, got, 4, n - 4, (jbyte *)c->body);
			c->size = (size_t)n - 4;
			c->body[c->size] = 0;
			c->status = (int)((u32)head[0] << 24 | (u32)head[1] << 16 | (u32)head[2] << 8 | head[3]);
		}
	}
	(*env)->PopLocalFrame(env, NULL);
}

static bool client_load(bust_cheevos_http *const h)
{
	JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
	h->java_class = bust_android_class(env, "io.opengroove.engine.BustHttp");
	h->java_request = h->java_class ? (*env)->GetStaticMethodID(env, h->java_class, "request",
		"(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)[B") : NULL;
	if (env && (*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
		h->java_request = NULL;
	}
	return h->java_request != NULL;
}
#elif RA_CLIENT == RA_CLIENT_WINHTTP
/* The request's texts are ASCII or UTF-8; WinHTTP takes UTF-16. Freed by the caller; NULL without memory. */
static wchar_t *wide(char const *const text)
{
	int const n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
	wchar_t *const w = n > 0 ? malloc((size_t)n * sizeof(*w)) : NULL;
	if (w) {
		MultiByteToWideChar(CP_UTF8, 0, text, -1, w, n);
	}
	return w;
}

/* The answer's body read to its end; false when it is cut short or too long. */
static bool winhttp_body(HINTERNET const req, ra_call *const c)
{
	for (;;) {
		DWORD avail = 0, got = 0;
		if (!WinHttpQueryDataAvailable(req, &avail)) {
			return false;
		}
		if (!avail) {
			return true;
		}
		if (c->size + avail > RA_HTTP_BODY_MAX) {
			return false;
		}
		if (c->size + avail + 1 > c->room) {
			size_t const room = (c->size + avail + 1) * 2;
			char *const body = realloc(c->body, room);
			if (!body) {
				return false;
			}
			c->body = body;
			c->room = room;
		}
		if (!WinHttpReadData(req, c->body + c->size, avail, &got)) {
			return false;
		}
		c->size += got;
		c->body[c->size] = 0;
	}
}

/* WinHTTP, synchronous on this worker's thread: a session a request, the system's proxy settings. */
static void call_run(void *const work)
{
	ra_call *const c = work;
	wchar_t *const url = wide(c->url), *const agent = wide(c->user_agent);
	wchar_t host[256], path[4096], query[2048], type[200];
	URL_COMPONENTS parts = { .dwStructSize = sizeof(parts), .lpszHostName = host, .dwHostNameLength = 256, .lpszUrlPath = path, .dwUrlPathLength = 2048,
		.lpszExtraInfo = query, .dwExtraInfoLength = 2048 };
	HINTERNET session = NULL, conn = NULL, req = NULL;
	bool ok = url && agent && WinHttpCrackUrl(url, 0, 0, &parts);
	if (ok) {
		session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		conn = session ? WinHttpConnect(session, host, parts.nPort, 0) : NULL;
		wcscat(path, query);   /* the request's object is the path with its query */
		req = conn ? WinHttpOpenRequest(conn, c->post ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
			parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
		ok = req != NULL && WinHttpSetTimeouts(req, 10000, 10000, 30000, 30000);
	}
	if (ok) {
		DWORD const length = c->post ? (DWORD)strlen(c->post) : 0;
		int const typed = c->post && c->content_type ? _snwprintf(type, 200, L"Content-Type: %hs\r\n", c->content_type) : 0;
		ok = typed >= 0 && typed < 200
			&& WinHttpSendRequest(req, typed ? type : WINHTTP_NO_ADDITIONAL_HEADERS, typed ? (DWORD)typed : 0, c->post ? c->post : WINHTTP_NO_REQUEST_DATA,
				length, length, 0)
			&& WinHttpReceiveResponse(req, NULL);
	}
	if (ok) {
		DWORD status = 0, size = sizeof(status);
		ok = WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
			WINHTTP_NO_HEADER_INDEX) && winhttp_body(req, c);
		c->status = ok ? (int)status : 0;
	}
	if (!ok) {
		c->size = 0;
	}
	if (req) {
		WinHttpCloseHandle(req);
	}
	if (conn) {
		WinHttpCloseHandle(conn);
	}
	if (session) {
		WinHttpCloseHandle(session);
	}
	free(url);
	free(agent);
}

static bool client_load(bust_cheevos_http *const h)
{
	(void)h;
	return true;
}
#elif RA_CLIENT == RA_CLIENT_IOS
static void call_run(void *const work)
{
	ra_call *const c = work;
	c->status = bust_ios_http_request(c->url, c->post, c->content_type, c->user_agent, RA_HTTP_BODY_MAX, &c->body, &c->size);
}

static bool client_load(bust_cheevos_http *const h)
{
	(void)h;
	return true;
}
#else
static void call_run(void *const work)
{
	(void)work;
}

static bool client_load(bust_cheevos_http *const h)
{
	(void)h;
	return false;
}
#endif

bust_cheevos_http *bust_cheevos_http_open(void)
{
	bust_cheevos_http *const h = calloc(1, sizeof(*h));
	if (!h) {
		return NULL;
	}
	if (!client_load(h) || !(h->jobs = bust_jobs_create(RA_HTTP_THREADS))) {
		free(h);
		return NULL;
	}
	return h;
}

void bust_cheevos_http_close(bust_cheevos_http *const h)
{
	if (h) {
		bust_jobs_destroy(h->jobs, call_free);
#if RA_CLIENT == RA_CLIENT_ANDROID
		JNIEnv *const env = (JNIEnv *)SDL_GetAndroidJNIEnv();
		if (env && h->java_class) {
			(*env)->DeleteGlobalRef(env, h->java_class);
		}
#endif
		free(h);
	}
}

void bust_cheevos_http_send(void *const ctx, u32 const id, bust_cheevos_request const *const req)
{
	bust_cheevos_http *const h = ctx;
	ra_call *const c = calloc(1, sizeof(*c));
	if (c) {
		c->http = h;
		c->id = id;
		c->url = copy(req->url);
		c->post = copy(req->post);
		c->content_type = copy(req->content_type);
		c->user_agent = copy(req->user_agent);
		if (c->url && c->user_agent && (!req->post || c->post) && bust_jobs_add(h->jobs, call_run, c)) {
			return;
		}
		call_free(c);
	}
	if (h->failed_count < RA_HTTP_FAILED) {
		h->failed[h->failed_count++] = id;
	}
}

bool bust_cheevos_http_fetch(bust_cheevos_http *const h, char const *const url, char const *const user_agent, bust_cheevos_http_file *const done,
	void *const ctx, u32 const tag)
{
	ra_call *const c = h && done ? calloc(1, sizeof(*c)) : NULL;
	if (!c) {
		return false;
	}
	c->http = h;
	c->id = tag;
	c->url = copy(url);
	c->user_agent = copy(user_agent);
	c->file_done = done;
	c->file_ctx = ctx;
	if (c->url && c->user_agent && bust_jobs_add(h->jobs, call_run, c)) {
		return true;
	}
	call_free(c);
	return false;
}

int bust_cheevos_http_pump(bust_cheevos_http *const h, bust_cheevos *const ra)
{
	int handed = 0;
	/* an answer may make the client send again, which may fail again: the list is taken first */
	u32 failed[RA_HTTP_FAILED];
	int const failed_count = h->failed_count;
	memcpy(failed, h->failed, sizeof(failed));
	h->failed_count = 0;
	for (int i = 0; i < failed_count; i++, handed++) {
		bust_cheevos_answer(ra, failed[i], 0, NULL, 0);
	}
	for (ra_call *c; (c = bust_jobs_take(h->jobs)) != NULL; handed++) {
		if (c->file_done) {
			c->file_done(c->file_ctx, c->id, c->status, c->body, c->size);
		} else {
			bust_cheevos_answer(ra, c->id, c->status, c->body, c->size);
		}
		call_free(c);
	}
	return handed;
}
