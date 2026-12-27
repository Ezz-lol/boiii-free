#include "http.hpp"

#include <curl/curl.h>
#include <gsl-lite/gsl-lite.hpp>

#pragma comment(lib, "ws2_32.lib")

namespace utils::http {
namespace {
struct progress_helper {
  const std::function<void(size_t)> *callback{};
  std::exception_ptr exception{};
};

int progress_callback(void *clientp, const curl_off_t /*dltotal*/,
                      const curl_off_t dlnow, const curl_off_t /*ultotal*/,
                      const curl_off_t /*ulnow*/) {
  progress_helper *helper = static_cast<progress_helper *>(clientp);

  try {
    if (*helper->callback) {
      (*helper->callback)(dlnow);
    }
  } catch (...) {
    helper->exception = std::current_exception();
    return -1;
  }

  return 0;
}

size_t write_callback(void *contents, const size_t size, const size_t nmemb,
                      void *userp) {
  std::string *buffer = static_cast<std::string *>(userp);

  const size_t total_size = size * nmemb;
  buffer->append(static_cast<char *>(contents), total_size);
  return total_size;
}
} // namespace

std::optional<std::string> get_data(const std::string_view &url,
                                    const headers &headers,
                                    const std::function<void(size_t)> &callback,
                                    const uint32_t retries) {
  curl_slist *header_list = nullptr;
  CURL *curl = curl_easy_init();
  if (!curl) {
    return {};
  }

  auto _ = gsl_lite::finally([&]() {
    curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);
  });

  for (const auto &header : headers) {
    const std::string data = header.first + ": " + header.second;
    header_list = curl_slist_append(header_list, data.data());
  }

  std::string buffer{};
  progress_helper helper{};
  helper.callback = &callback;

  // Add Accept header for binary data to prevent CDN content modification
  header_list =
      curl_slist_append(header_list, "Accept: application/octet-stream");

  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
  curl_easy_setopt(curl, CURLOPT_URL, url.data());
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
  curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_callback);
  curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &helper);
  curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "ezz-updater/1.0");
  curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
  // Request raw data without encoding modifications
  curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING,
                   PREFERRED_ACCEPT_ENCODING_HEADER);

  for (uint32_t i = 0u; i < retries + 1; ++i) {
    // Due to CURLOPT_FAILONERROR, CURLE_OK will not be met when the server
    // returns 400 or 500
    if (curl_easy_perform(curl) == CURLE_OK) {
      long http_code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

      if (http_code >= 200) {
        return {std::move(buffer)};
      }

      throw std::runtime_error("Bad status code " + std::to_string(http_code) +
                               " met while trying to download file " +
                               std::string(url));
    }

    if (helper.exception) {
      std::rethrow_exception(helper.exception);
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    if (http_code > 0) {
      break;
    }
  }

  return {};
}

std::optional<std::string> post_data(const std::string_view &url,
                                     const std::string &post_body,
                                     const uint32_t timeout_sec) {
  CURL *curl = curl_easy_init();
  if (!curl) {
    return {};
  }

  curl_slist *header_list = curl_slist_append(
      nullptr, "Content-Type: application/x-www-form-urlencoded");
  auto _ = gsl_lite::finally([&]() {
    curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);
  });

  std::string buffer{};
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_URL, url.data());
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body.data());
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_sec));
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "ezz-updater/1.0");
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);

  const CURLcode code = curl_easy_perform(curl);
  if (code != CURLE_OK) {
    return {};
  }

  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
  if (http_code != 200) {
    return {};
  }

  return {std::move(buffer)};
}

std::future<std::optional<std::string>>
get_data_async(const std::string_view &url, const headers &headers) {
  return std::async(std::launch::async,
                    [url, headers]() { return get_data(url, headers); });
}
} // namespace utils::http
