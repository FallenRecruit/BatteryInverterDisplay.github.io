// CaptiveDns.cpp - minimal DNS responder (RFC 1035 message format)
#include "CaptiveDns.h"
#include "NetManager.h"

#include <stdint.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "lwip/sockets.h"

namespace {

const char*  TAG_DNS = "captive_dns";
const size_t HEADER_BYTES = 12;
const size_t MAX_QUERY_BYTES = 512;
const size_t ANSWER_BYTES = 16;
const uint8_t AP_ADDRESS[4] = {192, 168, 4, 1};

// Offset just past the first question, or 0 if the packet is not a usable query
size_t questionEnd(const uint8_t* packet, size_t length) {
    if (length < HEADER_BYTES) return 0;
    bool isResponse = packet[2] & 0x80;
    uint16_t questions = (uint16_t)(packet[4] << 8 | packet[5]);
    if (isResponse || questions == 0) return 0;

    size_t pos = HEADER_BYTES;
    while (pos < length && packet[pos] != 0) {
        if (packet[pos] > 63) return 0;                   // no compression in a question
        pos += packet[pos] + 1;
    }
    size_t end = pos + 1 + 4;                             // zero byte, type, class
    return (pos < length && end <= length) ? end : 0;
}

// Rewrites the query in place as a response. Returns its length, 0 to ignore.
// 'packet' must have room for MAX_QUERY_BYTES + ANSWER_BYTES.
size_t buildReply(uint8_t* packet, size_t length) {
    size_t end = questionEnd(packet, length);
    if (end == 0) return 0;
    bool wantsIpv4 = packet[end - 4] == 0 && packet[end - 3] == 1;   // type A

    packet[2] = 0x80 | (packet[2] & 0x01);                // response, keep "recursion desired"
    packet[3] = 0x80;                                     // recursion available, no error
    packet[4] = 0;  packet[5] = 1;                        // one question
    packet[6] = 0;  packet[7] = wantsIpv4 ? 1 : 0;        // answers
    memset(packet + 8, 0, 4);                             // drop authority/additional records
    if (!wantsIpv4) return end;                           // e.g. AAAA: name exists, no record

    const uint8_t answer[ANSWER_BYTES] = {
        0xC0, 0x0C,             // name: pointer to the question
        0x00, 0x01,             // type A
        0x00, 0x01,             // class IN
        0x00, 0x00, 0x00, 0x3C, // TTL 60 s
        0x00, 0x04,             // 4 data bytes
        AP_ADDRESS[0], AP_ADDRESS[1], AP_ADDRESS[2], AP_ADDRESS[3]};
    memcpy(packet + end, answer, sizeof(answer));
    return end + sizeof(answer);
}

void dnsTask(void* param) {
    int sock = (int)(intptr_t)param;
    static uint8_t packet[MAX_QUERY_BYTES + ANSWER_BYTES];
    for (;;) {
        sockaddr_in from = {};
        socklen_t fromLength = sizeof(from);
        int received = recvfrom(sock, packet, MAX_QUERY_BYTES, 0, (sockaddr*)&from, &fromLength);
        if (received < 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        NetInfo net;
        netGetInfo(net);
        if (net.mode != NET_AP) continue;                 // back on the home network: stay silent
        size_t reply = buildReply(packet, (size_t)received);
        if (reply > 0) sendto(sock, packet, reply, 0, (sockaddr*)&from, fromLength);
    }
}

}  // namespace

bool captiveDnsStart() {
    static bool started = false;
    if (started) return true;

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) return false;
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(53);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (sockaddr*)&address, sizeof(address)) != 0
        || xTaskCreatePinnedToCore(dnsTask, "dns", 3 * 1024, (void*)(intptr_t)sock, 2, nullptr, 0) != pdPASS) {
        close(sock);
        return false;
    }
    started = true;
    ESP_LOGI(TAG_DNS, "Started");
    return true;
}
