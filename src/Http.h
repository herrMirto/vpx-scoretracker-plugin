// license:GPLv3+
// One HTTPS request through the operating system's own network library.
#pragma once
#include <string>

namespace ScoreTracker {
struct HttpResponse { int status = 0; std::string body; };
// Both wait a few seconds at most and throw when there is no answer.
HttpResponse HttpGet(const std::string& url);
// Sends JSON, or another type of content, with a Bearer key.
HttpResponse HttpPost(const std::string& url, const std::string& key, const std::string& body, const std::string& type = "application/json");
}
