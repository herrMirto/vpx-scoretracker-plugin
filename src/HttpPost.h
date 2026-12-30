// license:GPLv3+
// One HTTPS request through the operating system's own network library.
#pragma once
#include <string>

namespace ScoreTracker {
struct HttpResponse { int status = 0; std::string body; };
// Sends JSON with a Bearer key and waits a few seconds at most. Throws when there is no answer.
HttpResponse HttpPost(const std::string& url, const std::string& key, const std::string& json);
}
