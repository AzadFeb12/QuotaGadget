#include "platform/Http.h"
#include "core/Types.h"
#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace {
constexpr size_t maxBody = 4 * 1024 * 1024;
NSString* string(std::wstring_view value) {
    const auto bytes = qg::wideToUtf8(value);
    return [[NSString alloc] initWithBytes:bytes.data() length:bytes.size() encoding:NSUTF8StringEncoding];
}
} // namespace

@interface QGRequest : NSObject <NSURLSessionDataDelegate>
@property(nonatomic) BOOL loopback;
@property(nonatomic) BOOL failed;
@property(nonatomic) NSInteger status;
@property(nonatomic, strong) NSMutableData* bytes;
@property(nonatomic, strong) dispatch_semaphore_t done;
@end

@implementation QGRequest
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task
        willPerformHTTPRedirection:(NSHTTPURLResponse*)response newRequest:(NSURLRequest*)request
                 completionHandler:(void (^)(NSURLRequest*))complete {
    complete(nil);
}
- (void)URLSession:(NSURLSession*)session didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
 completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))complete {
    NSURLProtectionSpace* space = challenge.protectionSpace;
    if (![space.authenticationMethod isEqual:NSURLAuthenticationMethodServerTrust]) {
        complete(NSURLSessionAuthChallengeRejectProtectionSpace, nil);
        return;
    }
    SecTrustRef trust = space.serverTrust;
    if (self.loopback && [space.host isEqual:@"127.0.0.1"] && trust) {
        // Trust the local daemon's signing certificate only for this connection. Keep its TLS name/date policy.
        NSArray* chain = CFBridgingRelease(SecTrustCopyCertificateChain(trust));
        if (chain.count && SecTrustSetAnchorCertificates(trust, (__bridge CFArrayRef)@[chain.lastObject]) == errSecSuccess &&
            SecTrustSetAnchorCertificatesOnly(trust, true) == errSecSuccess && SecTrustEvaluateWithError(trust, nullptr)) {
            complete(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:trust]);
            return;
        }
    }
    complete(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveResponse:(NSURLResponse*)response
 completionHandler:(void (^)(NSURLSessionResponseDisposition))complete {
    self.status = [(NSHTTPURLResponse*)response statusCode];
    if (response.expectedContentLength > static_cast<int64_t>(maxBody)) {
        self.failed = YES;
        complete(NSURLSessionResponseCancel);
    } else complete(NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data {
    if (data.length > maxBody - self.bytes.length) {
        self.failed = YES;
        [task cancel];
    } else if (!self.failed) [self.bytes appendData:data];
}
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    if (error) self.failed = YES;
    dispatch_semaphore_signal(self.done);
}
@end

namespace qg {
namespace {
HttpReply request(const wchar_t* host, unsigned short port, bool tls, bool local, const std::wstring& path,
                  const std::wstring& headers, const std::string& body, CancelToken stop) {
    @autoreleasepool {
        if (stop.stop_requested() || !port || !path.starts_with(L'/')) return {};
        NSURLComponents* url = [[NSURLComponents alloc] init];
        url.scheme = tls ? @"https" : @"http";
        url.host = string(host);
        url.port = @(port);
        const auto query = path.find(L'?');
        url.percentEncodedPath = string(std::wstring_view(path).substr(0, query));
        if (query != path.npos) url.percentEncodedQuery = string(std::wstring_view(path).substr(query + 1));
        if (!url.URL) return {};
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:url.URL];
        if (!body.empty()) {
            req.HTTPMethod = @"POST";
            req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
        }
        for (NSString* line in [string(headers) componentsSeparatedByString:@"\r\n"]) {
            if (!line.length) continue;
            const NSRange separator = [line rangeOfString:@":"];
            if (separator.location == NSNotFound) return {};
            NSString* value = [[line substringFromIndex:NSMaxRange(separator)]
                    stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
            [req setValue:value forHTTPHeaderField:[line substringToIndex:separator.location]];
        }
        NSURLSessionConfiguration* config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        config.waitsForConnectivity = NO;
        config.HTTPShouldSetCookies = NO;
        config.HTTPCookieStorage = nil;
        config.URLCredentialStorage = nil;
        config.URLCache = nil;
        config.timeoutIntervalForRequest = local ? 1.5 : 8;
        config.timeoutIntervalForResource = local ? 4 : 20;
        if (local) config.connectionProxyDictionary = @{};
        QGRequest* state = [[QGRequest alloc] init];
        state.loopback = local;
        state.done = dispatch_semaphore_create(0);
        state.bytes = [NSMutableData data];
        NSURLSession* session = [NSURLSession sessionWithConfiguration:config delegate:state delegateQueue:nil];
        NSURLSessionDataTask* task = [session dataTaskWithRequest:req];
        [task resume];
        const auto until = GetTickCount64() + (local ? 4000 : 20000);
        while (dispatch_semaphore_wait(state.done, dispatch_time(DISPATCH_TIME_NOW, 25 * NSEC_PER_MSEC))) {
            if (stop.stop_requested() || GetTickCount64() >= until) {
                [session invalidateAndCancel];
                return {};
            }
        }
        [session finishTasksAndInvalidate];
        if (state.failed || stop.stop_requested()) return {};
        HttpReply reply;
        reply.status = static_cast<unsigned long>(state.status);
        if (reply.status >= 200 && reply.status < 300) {
            if (!state.bytes.length) return {};
            try {
                reply.data = Json::parse({static_cast<const char*>(state.bytes.bytes), state.bytes.length});
            } catch (const std::exception&) { return {}; }
        }
        return reply;
    }
}
} // namespace

HttpReply httpsRequest(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                       const std::string& body, CancelToken stop) {
    return request(host, 443, true, false, path, headers, body, stop);
}
HttpReply loopbackRequest(unsigned short port, bool tls, const std::wstring& path, const std::wstring& headers,
                          const std::string& body, CancelToken stop) {
    return request(L"127.0.0.1", port, tls, true, path, headers, body, stop);
}
} // namespace qg
