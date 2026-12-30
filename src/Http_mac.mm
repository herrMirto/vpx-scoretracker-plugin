// license:GPLv3+
#include "Http.h"
#include <stdexcept>
#import <Foundation/Foundation.h>

namespace ScoreTracker {
namespace {
// Without a key it is a GET.
HttpResponse Send(const std::string& url, const std::string& key, const std::string& body, const std::string& type) {
   @autoreleasepool {
      NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:@(url.c_str())]];
      if (!key.empty()) {
         request.HTTPMethod = @"POST";
         request.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
         [request setValue:@(type.c_str()) forHTTPHeaderField:@"Content-Type"];
         [request setValue:@(("Bearer " + key).c_str()) forHTTPHeaderField:@"Authorization"];
      }
      NSURLSessionConfiguration* configuration = NSURLSessionConfiguration.ephemeralSessionConfiguration;
      configuration.timeoutIntervalForRequest = 8;
      configuration.timeoutIntervalForResource = 8;
      NSURLSession* session = [NSURLSession sessionWithConfiguration:configuration];
      __block HttpResponse response;
      dispatch_semaphore_t done = dispatch_semaphore_create(0);
      [[session dataTaskWithRequest:request completionHandler:^(NSData* data, NSURLResponse* answer, NSError* error) {
         if (!error && [answer isKindOfClass:NSHTTPURLResponse.class]) {
            response.status = int(((NSHTTPURLResponse*)answer).statusCode);
            response.body.assign(static_cast<const char*>(data.bytes), data.length);
         }
         dispatch_semaphore_signal(done);
      }] resume];
      dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
      [session finishTasksAndInvalidate];
      if (!response.status) throw std::runtime_error("No connection");
      return response;
   }
}
}
HttpResponse HttpGet(const std::string& url) { return Send(url, {}, {}, {}); }
HttpResponse HttpPost(const std::string& url, const std::string& key, const std::string& body, const std::string& type) { return Send(url, key, body, type); }
}
