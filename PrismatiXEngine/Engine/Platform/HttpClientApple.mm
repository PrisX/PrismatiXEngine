// ctx.net.fetch on macOS and iOS: one NSURLSession request, waited for on the
// request's own thread (HttpClient.cpp runs each on a thread of its own). An
// ephemeral session: no cookies, no cache and no stored credentials.
#include "Engine/Platform/HttpClient.h"

#import <Foundation/Foundation.h>

#include <string>

namespace px::platform {

HttpResponse PerformAppleRequest(const HttpRequest& request) {
    HttpResponse response;
    @autoreleasepool {
        NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:request.url.c_str()]];
        if (url == nil) {
            response.error = "the address is not a URL";
            return response;
        }
        NSURLSessionConfiguration* configuration = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        configuration.HTTPCookieAcceptPolicy = NSHTTPCookieAcceptPolicyNever;
        configuration.HTTPShouldSetCookies = NO;
        configuration.HTTPCookieStorage = nil;
        configuration.URLCredentialStorage = nil;
        configuration.URLCache = nil;
        configuration.timeoutIntervalForRequest = HttpClient::kTimeoutSeconds;
        configuration.timeoutIntervalForResource = HttpClient::kTimeoutSeconds;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:configuration];
        NSMutableURLRequest* call = [NSMutableURLRequest requestWithURL:url];
        call.HTTPMethod = [NSString stringWithUTF8String:request.method.c_str()];
        call.HTTPShouldHandleCookies = NO;
        for (const auto& [name, value] : request.headers)
            [call setValue:[NSString stringWithUTF8String:value.c_str()]
                forHTTPHeaderField:[NSString stringWithUTF8String:name.c_str()]];
        if (!request.body.empty())
            call.HTTPBody = [NSData dataWithBytes:request.body.data() length:request.body.size()];

        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block NSData* received = nil;
        __block NSURLResponse* answer = nil;
        __block NSError* failure = nil;
        NSURLSessionDataTask* task =
            [session dataTaskWithRequest:call
                       completionHandler:^(NSData* data, NSURLResponse* result, NSError* error) {
                         received = data;
                         answer = result;
                         failure = error;
                         dispatch_semaphore_signal(done);
                       }];
        [task resume];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        [session finishTasksAndInvalidate];

        if (failure != nil) {
            const char* why = failure.localizedDescription.UTF8String;
            response.error = failure.code == NSURLErrorTimedOut
                                 ? "no answer within " + std::to_string(HttpClient::kTimeoutSeconds) + " s"
                                 : std::string(why != nullptr ? why : "network error");
            return response;
        }
        if (received != nil && received.length > HttpClient::kMaxBody) {
            response.error = "the answer is larger than " + std::to_string(HttpClient::kMaxBody) + " bytes";
            return response;
        }
        if ([answer isKindOfClass:[NSHTTPURLResponse class]]) {
            NSHTTPURLResponse* http = (NSHTTPURLResponse*)answer;
            response.status = static_cast<int>(http.statusCode);
            NSString* type = [http valueForHTTPHeaderField:@"Content-Type"];
            if (type != nil && type.UTF8String != nullptr) response.contentType = type.UTF8String;
        }
        if (received != nil && received.length > 0)
            response.body.assign(static_cast<const char*>(received.bytes), received.length);
    }
    return response;
}

}  // namespace px::platform
