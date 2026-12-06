// Runs on a PC, not on the display. From the project folder, with ESP-IDF's cJSON:
//   g++ -std=c++17 -Wall -Wextra -I main -I %IDF_PATH%/components/json/cJSON ^
//       tools/tests/UpdateManifestTest.cpp main/UpdateManifest.cpp %IDF_PATH%/components/json/cJSON/cJSON.c -o um_test.exe
#include "UpdateManifest.h"
#define _CRT_SECURE_NO_WARNINGS     // the Visual Studio compiler dislikes strcpy in a test
#include <stdio.h>
#include <string.h>
#include <string>

static int s_failures = 0;
static void check(bool good, const char* what) {
    if (!good) s_failures++;
    printf("%s %s\n", good ? "pass" : "FAIL", what);
}

static const char* GOOD =
    "{\"project\":\"inverter_display\",\"version\":\"1.4.0\",\"build\":\"D370FABD\","
    "\"file\":\"inverter_display-1.4.0-d370fabd.bin\",\"size\":1505152,"
    "\"sha256\":\"AABBCCDDEEFF00112233445566778899aabbccddeeff00112233445566778899\"}";

static const char* parse(const std::string& json, UpdateManifest& m) { return manifestParse(json.c_str(), json.size(), m); }

// A copy of the good manifest with one field replaced
static std::string with(const char* key, const char* replacement) {
    std::string text = GOOD;
    std::string needle = std::string("\"") + key + "\":";
    size_t start = text.find(needle);
    size_t valueStart = start + needle.size();
    size_t valueEnd = text.find_first_of(",}", valueStart);
    if (text[valueStart] == '"') valueEnd = text.find('"', valueStart + 1) + 1;
    return text.substr(0, valueStart) + replacement + text.substr(valueEnd);
}

static void urlTests() {
    check(updateUrlIsValid("https://example.github.io/Repo/firmware/manifest.json"), "https address is valid");
    check(updateUrlIsValid("https://host:8443/a.json"), "address with a port is valid");
    check(!updateUrlIsValid("http://example.com/manifest.json"), "http is refused");
    check(!updateUrlIsValid("HTTPS://example.com/manifest.json"), "upper-case scheme is refused");
    check(!updateUrlIsValid("ftp://example.com/x"), "other scheme is refused");
    check(!updateUrlIsValid("https://"), "no host is refused");
    check(!updateUrlIsValid("https:///manifest.json"), "empty host is refused");
    check(!updateUrlIsValid("https://:443/x"), "port without host is refused");
    check(!updateUrlIsValid("https://user:pass@example.com/x"), "user name and password are refused");
    check(!updateUrlIsValid("https://example.com/a b.json"), "space is refused");
    check(!updateUrlIsValid("https://example.com/a\tb"), "tab is refused");
    check(!updateUrlIsValid("https://example.com/\xC3\xA9"), "non-ASCII is refused");
    check(!updateUrlIsValid(""), "empty is refused");
    check(!updateUrlIsValid(nullptr), "null is refused");
    std::string longUrl = "https://example.com/" + std::string(UPDATE_URL_MAX, 'a');
    check(!updateUrlIsValid(longUrl.c_str()), "too long is refused");
    std::string fits = "https://example.com/" + std::string(UPDATE_URL_MAX - 1 - 20, 'a');
    check(updateUrlIsValid(fits.c_str()), "longest that fits is accepted");
    check(updateUrlIsValid("https://example.com/x@y.json"), "'@' in the path is fine");
}

static void parseTests() {
    UpdateManifest m;
    check(parse(GOOD, m) == nullptr, "good manifest parses");
    check(!strcmp(m.project, "inverter_display") && !strcmp(m.version, "1.4.0"), "fields are copied");
    check(!strcmp(m.build, "d370fabd"), "build id is lower-cased");
    check(!strcmp(m.sha256, "aabbccddeeff00112233445566778899aabbccddeeff00112233445566778899"), "checksum is lower-cased");
    check(m.size == 1505152, "size is read");

    UpdateManifest untouched;
    memset(&untouched, 0x5A, sizeof(untouched));
    UpdateManifest copy = untouched;
    check(parse(with("version", "\"1.0 beta\""), copy) != nullptr && memcmp(&copy, &untouched, sizeof(copy)) == 0,
          "a rejected manifest leaves the output alone");

    check(manifestParse(nullptr, 0, m) != nullptr, "null text is refused");
    check(manifestParse("", 0, m) != nullptr, "empty text is refused");
    check(parse("not json", m) != nullptr, "garbage is refused");
    check(parse("[1,2,3]", m) != nullptr, "an array is refused");
    check(parse("{}", m) != nullptr, "an empty object is refused");

    for (const char* key : {"project", "version", "build", "file", "size", "sha256"}) {
        std::string text = GOOD;
        std::string needle = std::string("\"") + key + "\":";
        size_t at = text.find(needle);
        std::string renamed = text.substr(0, at) + "\"x" + key + "\":" + text.substr(at + needle.size());
        check(parse(renamed, m) != nullptr, (std::string("missing ") + key + " is refused").c_str());
    }
    check(parse(with("version", "1"), m) != nullptr, "a number where text belongs is refused");
    check(parse(with("size", "\"1505152\""), m) != nullptr, "text where a number belongs is refused");
    check(parse(with("size", "1023"), m) != nullptr, "tiny size is refused");
    check(parse(with("size", "0"), m) != nullptr, "zero size is refused");
    check(parse(with("size", "-5"), m) != nullptr, "negative size is refused");
    check(parse(with("size", "4194305"), m) != nullptr, "size above a slot is refused");
    check(parse(with("size", "4194304"), m) == nullptr, "size of exactly a slot is accepted");
    check(parse(with("size", "2000.5"), m) != nullptr, "fractional size is refused");
    check(parse(with("size", "1e12"), m) != nullptr, "huge size is refused");

    check(parse(with("file", "\"../x.bin\""), m) != nullptr, "'..' in the file name is refused");
    check(parse(with("file", "\"a/b.bin\""), m) != nullptr, "a folder in the file name is refused");
    check(parse(with("file", "\"a\\\\b.bin\""), m) != nullptr, "backslash in the file name is refused");
    check(parse(with("file", "\"https://evil.example/x.bin\""), m) != nullptr, "a full address as file name is refused");
    check(parse(with("file", "\"x.bin?token=1\""), m) != nullptr, "a query in the file name is refused");
    check(parse(with("file", "\"x%2e.bin\""), m) != nullptr, "percent in the file name is refused");
    check(parse(with("file", "\"x.bin \""), m) != nullptr, "trailing space is refused");
    check(parse(with("file", "\"x.txt\""), m) != nullptr, "a file that is not .bin is refused");
    check(parse(with("file", "\".bin\""), m) != nullptr, "just an extension is refused");
    check(parse(with("file", "\".hidden.bin\""), m) != nullptr, "a leading dot is refused");
    check(parse(with("file", "\"\""), m) != nullptr, "an empty file name is refused");
    std::string longName = "\"" + std::string(100, 'a') + ".bin\"";
    check(parse(with("file", longName.c_str()), m) != nullptr, "an over-long file name is refused");

    check(parse(with("sha256", "\"abc\""), m) != nullptr, "short checksum is refused");
    check(parse(with("sha256", "\"zzbbccddeeff00112233445566778899aabbccddeeff00112233445566778899\""), m) != nullptr,
          "non-hex checksum is refused");
    check(parse(with("build", "\"xyz1\""), m) != nullptr, "non-hex build id is refused");
    check(parse(with("build", "\"abc\""), m) != nullptr, "a build id under 4 digits is refused");
    check(parse(with("build", "\"aaaaaaaaaaaaaaaaa\""), m) != nullptr, "a build id over 16 digits is refused");
    check(parse(with("version", "\"1.4.0\\n\""), m) != nullptr, "a newline in the version is refused");
    check(parse(with("project", "\"a b\""), m) != nullptr, "a space in the project is refused");
    std::string longVersion = "\"" + std::string(40, '1') + "\"";
    check(parse(with("version", longVersion.c_str()), m) != nullptr, "an over-long version is refused");
}

static void compareTests() {
    UpdateManifest m;
    parse(GOOD, m);                                                            // 1.4.0, d370fabd
    check(updateCompare("1.3.0", "11111111", m) == UPDATE_AVAILABLE, "newer minor is available");
    check(updateCompare("1.3.9", "11111111", m) == UPDATE_AVAILABLE, "1.3.9 is below 1.4.0");
    check(updateCompare("0.9.9", "11111111", m) == UPDATE_AVAILABLE, "newer major is available");
    check(updateCompare("1.4.0", "d370fabd", m) == UPDATE_SAME_BUILD, "same version and build is up to date");
    check(updateCompare("1.4.0", "D370FABD", m) == UPDATE_SAME_BUILD, "build ids compare without case");
    check(updateCompare("1.4.0", "99999999", m) == UPDATE_AVAILABLE, "same version, other build is available");
    check(updateCompare("1.4.1", "d370fabd", m) == UPDATE_RUNNING_NEWER, "running patch is newer");
    check(updateCompare("2.0.0", "11111111", m) == UPDATE_RUNNING_NEWER, "running major is newer");
    check(updateCompare("1.10.0", "11111111", m) == UPDATE_RUNNING_NEWER, "1.10.0 is above 1.4.0 (numbers, not text)");
    check(updateCompare("1.4", "d370fabd", m) == UPDATE_SAME_BUILD, "1.4 equals 1.4.0");
    check(updateCompare("", "11111111", m) == UPDATE_AVAILABLE, "an unreadable running version gets the update");
    UpdateManifest beta = m;
    strcpy(beta.version, "1.4.0-rc1");
    check(updateCompare("1.4.0", "d370fabd", beta) == UPDATE_SAME_BUILD, "a suffix after the numbers is ignored");
}

static void fileUrlTests() {
    UpdateManifest m;
    parse(GOOD, m);
    char out[UPDATE_URL_MAX];
    check(updateFileUrl("https://a.github.io/Repo/firmware/manifest.json", m, out, sizeof(out))
          && !strcmp(out, "https://a.github.io/Repo/firmware/inverter_display-1.4.0-d370fabd.bin"), "file sits beside the manifest");
    check(updateFileUrl("https://a.github.io/manifest.json?v=2#top", m, out, sizeof(out))
          && !strcmp(out, "https://a.github.io/inverter_display-1.4.0-d370fabd.bin"), "a query or fragment is dropped");
    check(updateFileUrl("https://a.github.io", m, out, sizeof(out))
          && !strcmp(out, "https://a.github.io/inverter_display-1.4.0-d370fabd.bin"), "a bare host works");
    check(updateFileUrl("https://a.github.io/?x=a/b", m, out, sizeof(out))
          && !strcmp(out, "https://a.github.io/inverter_display-1.4.0-d370fabd.bin"), "a slash inside a query is ignored");
    check(!updateFileUrl("http://a.github.io/manifest.json", m, out, sizeof(out)), "http manifest address is refused");
    char small[40];
    check(!updateFileUrl("https://a.github.io/firmware/manifest.json", m, small, sizeof(small)), "too small a buffer is refused");
    check(strlen(small) < sizeof(small), "the too-small buffer is still terminated");
}

int main() {
    urlTests();
    parseTests();
    compareTests();
    fileUrlTests();
    printf("RESULT %d failures\n", s_failures);
    return s_failures ? 1 : 0;
}
