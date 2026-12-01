// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "compatibility_submit.h"

#include <cassert>
#include <cstdlib>
#include <curl/curl.h>

extern "C" CURL* nightshade_test_easy_init() {
    CURL* easy = curl_easy_init();
    assert(easy);
    if (const char* certificate = std::getenv("NIGHTSHADE_TEST_CA"))
        assert(curl_easy_setopt(easy, CURLOPT_CAINFO, certificate) == CURLE_OK);
    return easy;
}

int main(int argc, char** argv) {
    using namespace Nightshade::Compatibility;
    assert(argc == 4 && std::string_view(argv[3]).size() == 32);
    assert(ReportEndpoint("https://test.example:65535/") == "https://test.example:65535/v1/reports");
    for (const char* invalid : {"http://test.example", "https://", "https://test.example:0",
                               "https://test.example:65536", "https://a:b@test.example", "https://test.example//",
                               "https://test.example/path", "https://test.example?param", "https://a..b",
                               "https://.test.example", "https://test.example\\other", "https://test.example#hidden",
                               "https://test.example\r\nhttps://other.example"})
        assert(ReportEndpoint(invalid).empty());
    const auto endpoint = ConfiguredEndpoint(argv[1]);
    assert(!endpoint.empty());
    Draft report{Nightshade::Systems::System::nes, {ContentKind::game_bytes, {}}};
    report.content.digest.fill(0x42);
    const std::string body = Encode(report, "01.500.000", Outcome::played);
    std::atomic<bool> cancelled = true;
    assert(!Submit(endpoint, body, argv[3], cancelled));
    cancelled = false;
    assert(Submit(endpoint, body, argv[3], cancelled) == (std::string_view(argv[2]) == "accept"));
}
