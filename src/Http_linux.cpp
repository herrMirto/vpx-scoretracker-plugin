// license:GPLv3+
#include "Http.h"
#include <dlfcn.h>
#include <stdexcept>
#include <type_traits>

// libcurl is loaded only when needed, so the plugin still works on systems without it.
// These numbers are part of libcurl's stable binary interface.
namespace ScoreTracker {
namespace {
enum { URL = 10002, WRITE_DATA = 10001, WRITE_FUNCTION = 20011, POST_FIELDS = 10015, POST_FIELD_SIZE = 60, HTTP_HEADER = 10023,
   TIMEOUT = 13, FOLLOW_REDIRECTS = 52, USER_AGENT = 10018, NO_SIGNAL = 99, RESPONSE_CODE = 0x200002 };
struct Curl {
   void* (*init)() = nullptr;
   int (*setopt)(void*, int, ...) = nullptr;
   int (*perform)(void*) = nullptr;
   int (*getinfo)(void*, int, ...) = nullptr;
   void (*cleanup)(void*) = nullptr;
   void* (*append)(void*, const char*) = nullptr;
   void (*freeList)(void*) = nullptr;
   Curl() {
      void* library = nullptr;
      for (const char* name : {"libcurl.so.4", "libcurl-gnutls.so.4"}) if ((library = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
      if (!library) throw std::runtime_error("Install libcurl to use the internet");
      const auto load = [&](auto& function, const char* name) {
         function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
         if (!function) throw std::runtime_error("Install libcurl to use the internet");
      };
      load(init, "curl_easy_init"); load(setopt, "curl_easy_setopt"); load(perform, "curl_easy_perform");
      load(getinfo, "curl_easy_getinfo"); load(cleanup, "curl_easy_cleanup");
      load(append, "curl_slist_append"); load(freeList, "curl_slist_free_all");
   }
};
size_t Receive(char* data, size_t size, size_t count, void* body) {
   static_cast<std::string*>(body)->append(data, size * count);
   return size * count;
}
// Without a key it is a GET.
HttpResponse Send(const std::string& url, const std::string& key, const std::string& body, const std::string& type) {
   static const Curl curl;
   void* request = curl.init();
   if (!request) throw std::runtime_error("No connection");
   HttpResponse response;
   curl.setopt(request, URL, url.c_str());
   curl.setopt(request, USER_AGENT, "ScoreTracker");
   void* headers = nullptr;
   if (key.empty()) curl.setopt(request, FOLLOW_REDIRECTS, 1L);
   else {
      headers = curl.append(nullptr, ("Content-Type: " + type).c_str());
      headers = curl.append(headers, ("Authorization: Bearer " + key).c_str());
      curl.setopt(request, POST_FIELDS, body.c_str());
      curl.setopt(request, POST_FIELD_SIZE, long(body.size()));
      curl.setopt(request, HTTP_HEADER, headers);
   }
   curl.setopt(request, WRITE_FUNCTION, &Receive);
   curl.setopt(request, WRITE_DATA, &response.body);
   curl.setopt(request, TIMEOUT, 8L);
   curl.setopt(request, NO_SIGNAL, 1L);
   const bool good = curl.perform(request) == 0;
   long status = 0;
   curl.getinfo(request, RESPONSE_CODE, &status);
   curl.freeList(headers);
   curl.cleanup(request);
   if (!good || !status) throw std::runtime_error("No connection");
   response.status = int(status);
   return response;
}
}
HttpResponse HttpGet(const std::string& url) { return Send(url, {}, {}, {}); }
HttpResponse HttpPost(const std::string& url, const std::string& key, const std::string& body, const std::string& type) { return Send(url, key, body, type); }
}
