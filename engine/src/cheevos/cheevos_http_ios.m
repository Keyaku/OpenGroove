/* cheevos_http_ios.m — see cheevos_http_ios.h. Built with ARC (ports/ios/CMakeLists.txt). */
#import <Foundation/Foundation.h>

#include "cheevos_http_ios.h"

#include <stdlib.h>
#include <string.h>

/* A text of the request as the system's; nil for NULL or for bytes that are no UTF-8. */
static NSString *text(char const *const s)
{
	return s ? [NSString stringWithUTF8String:s] : nil;
}

int bust_ios_http_request(char const *const url, char const *const post, char const *const content_type, char const *const user_agent,
	size_t const max, char **const body, size_t *const size)
{
	*body = NULL;
	*size = 0;
	@autoreleasepool {
		NSString *const address = text(url);
		NSURL *const where = address ? [NSURL URLWithString:address] : nil;
		if (!where) {
			return 0;
		}
		NSMutableURLRequest *const req = [NSMutableURLRequest requestWithURL:where];
		[req setValue:text(user_agent) forHTTPHeaderField:@"User-Agent"];
		if (post) {
			req.HTTPMethod = @"POST";
			req.HTTPBody = [NSData dataWithBytes:post length:strlen(post)];
			[req setValue:text(content_type) forHTTPHeaderField:@"Content-Type"];
		}
		/* nothing of a request is written to the phone: no cookies, no cache, no kept credentials */
		NSURLSessionConfiguration *const conf = NSURLSessionConfiguration.ephemeralSessionConfiguration;
		conf.timeoutIntervalForRequest = 10.0;    /* without a byte from the server */
		conf.timeoutIntervalForResource = 30.0;   /* in all */
		NSURLSession *const session = [NSURLSession sessionWithConfiguration:conf];
		dispatch_semaphore_t const done = dispatch_semaphore_create(0);
		__block NSData *got = nil;
		__block int status = 0;
		NSURLSessionDataTask *const task = [session dataTaskWithRequest:req completionHandler:^(NSData *data, NSURLResponse *answer, NSError *error) {
			if (!error && [answer isKindOfClass:NSHTTPURLResponse.class]) {
				got = data;
				status = (int)((NSHTTPURLResponse *)answer).statusCode;
			}
			dispatch_semaphore_signal(done);
		}];
		[task resume];
		dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);   /* the handler is always called: 30 s at the most */
		[session finishTasksAndInvalidate];
		size_t const n = got.length;
		if (!status || n > max) {
			return 0;
		}
		*body = malloc(n + 1);
		if (!*body) {
			return 0;
		}
		if (n) {
			memcpy(*body, got.bytes, n);
		}
		(*body)[n] = 0;
		*size = n;
		return status;
	}
}
