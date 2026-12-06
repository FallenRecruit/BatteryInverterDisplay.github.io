// UpdateManifest.cpp
#include "UpdateManifest.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

namespace {

const size_t   MAX_VERSION_PARTS = 4;
const uint32_t MIN_FILE_BYTES = 1024;

bool isHex(char c) { return isxdigit((unsigned char)c) != 0; }

bool sameTextIgnoringCase(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    }
    return *a == *b;
}

// Copies a JSON string field, refusing missing, wrong-typed or too long values
bool takeString(const cJSON* in, const char* key, char* dst, size_t dstSize) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(in, key);
    if (!cJSON_IsString(item) || !item->valuestring) return false;
    size_t length = strlen(item->valuestring);
    if (length == 0 || length >= dstSize) return false;
    memcpy(dst, item->valuestring, length + 1);
    return true;
}

// Letters, digits and . _ + - only
bool isPlainText(const char* text) {
    for (const char* p = text; *p; p++) {
        if (!isalnum((unsigned char)*p) && *p != '.' && *p != '_' && *p != '+' && *p != '-') return false;
    }
    return true;
}

bool isFileName(const char* name) {
    size_t length = strlen(name);
    if (length < 5 || strcmp(name + length - 4, ".bin") != 0) return false;
    if (name[0] == '.' || strstr(name, "..")) return false;
    return isPlainText(name);                         // no '/', '\\', ':', '?', '%' or spaces
}

// "1.4.0" -> 1, 4, 0. Stops at the first character that is not a digit or a dot.
size_t versionParts(const char* text, uint32_t (&parts)[MAX_VERSION_PARTS]) {
    size_t count = 0;
    const char* p = text;
    while (count < MAX_VERSION_PARTS && isdigit((unsigned char)*p)) {
        uint32_t value = 0;
        while (isdigit((unsigned char)*p)) {
            if (value < 100000) value = value * 10 + (uint32_t)(*p - '0');
            p++;
        }
        parts[count++] = value;
        if (*p != '.') break;
        p++;
    }
    return count;
}

}  // namespace

bool updateUrlIsValid(const char* url) {
    static const char SCHEME[] = "https://";
    if (!url) return false;
    size_t length = strlen(url);
    if (length < sizeof(SCHEME) || length >= UPDATE_URL_MAX) return false;
    if (strncmp(url, SCHEME, sizeof(SCHEME) - 1) != 0) return false;
    const char* host = url + sizeof(SCHEME) - 1;
    if (*host == '/' || *host == '?' || *host == '#' || *host == ':') return false;    // needs a host name
    for (const char* p = url; *p; p++) {
        if ((unsigned char)*p <= ' ' || (unsigned char)*p >= 0x7F) return false;       // no spaces or control characters
    }
    size_t authority = strcspn(host, "/?#");
    if (memchr(host, '@', authority)) return false;                                    // no user name or password
    return true;
}

const char* manifestParse(const char* json, size_t length, UpdateManifest& out) {
    if (!json || length == 0) return "The update information is empty";
    cJSON* in = cJSON_ParseWithLength(json, length);
    if (!cJSON_IsObject(in)) {
        cJSON_Delete(in);
        return "The update information is not valid JSON";
    }
    UpdateManifest m;
    memset(&m, 0, sizeof(m));
    const char* error = nullptr;
    const cJSON* size = cJSON_GetObjectItemCaseSensitive(in, "size");

    if (!takeString(in, "project", m.project, sizeof(m.project)) || !isPlainText(m.project)) {
        error = "The update information has no usable project name";
    } else if (!takeString(in, "version", m.version, sizeof(m.version)) || !isPlainText(m.version)) {
        error = "The update information has no usable version";
    } else if (!takeString(in, "build", m.build, sizeof(m.build)) || strlen(m.build) < 4) {
        error = "The update information has no usable build id";
    } else if (!takeString(in, "file", m.file, sizeof(m.file)) || !isFileName(m.file)) {
        error = "The update file name is not allowed";
    } else if (!cJSON_IsNumber(size) || !(size->valuedouble >= MIN_FILE_BYTES)
               || !(size->valuedouble <= (double)UPDATE_MAX_BYTES) || size->valuedouble != floor(size->valuedouble)) {
        error = "The update size is not usable";
    } else if (!takeString(in, "sha256", m.sha256, sizeof(m.sha256)) || strlen(m.sha256) != 64) {
        error = "The update checksum is not usable";
    }
    if (!error) {
        for (const char* p = m.build; *p; p++) if (!isHex(*p)) error = "The update build id is not hex";
        for (char* p = m.sha256; *p; p++) {
            if (!isHex(*p)) error = "The update checksum is not hex";
            *p = (char)tolower((unsigned char)*p);
        }
        for (char* p = m.build; *p; p++) *p = (char)tolower((unsigned char)*p);
        m.size = (uint32_t)size->valuedouble;
    }
    cJSON_Delete(in);
    if (error) return error;
    out = m;
    return nullptr;
}

UpdateRelation updateCompare(const char* runningVersion, const char* runningBuild, const UpdateManifest& m) {
    uint32_t running[MAX_VERSION_PARTS] = {0, 0, 0, 0};
    uint32_t published[MAX_VERSION_PARTS] = {0, 0, 0, 0};
    versionParts(runningVersion, running);
    versionParts(m.version, published);
    for (size_t i = 0; i < MAX_VERSION_PARTS; i++) {
        if (published[i] > running[i]) return UPDATE_AVAILABLE;
        if (published[i] < running[i]) return UPDATE_RUNNING_NEWER;
    }
    return sameTextIgnoringCase(runningBuild, m.build) ? UPDATE_SAME_BUILD : UPDATE_AVAILABLE;
}

bool updateFileUrl(const char* manifestUrl, const UpdateManifest& m, char* out, size_t outSize) {
    if (!updateUrlIsValid(manifestUrl)) return false;
    size_t pathEnd = strcspn(manifestUrl, "?#");                  // a query or fragment does not belong to the folder
    const char* slash = nullptr;
    for (const char* p = manifestUrl + 8; p < manifestUrl + pathEnd; p++) if (*p == '/') slash = p;
    size_t folder = slash ? (size_t)(slash - manifestUrl) + 1 : pathEnd;        // "https://host" alone has no folder
    int written = snprintf(out, outSize, "%.*s%s%s", (int)folder, manifestUrl, slash ? "" : "/", m.file);
    return written > 0 && (size_t)written < outSize;
}
