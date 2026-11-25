// ModbusTcp.cpp - Modbus TCP over lwIP sockets. All multi-byte fields are big-endian.
#include "ModbusTcp.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "lwip/sockets.h"

namespace {

const int64_t DEADLINE_US = 2 * 1000 * 1000;

void put16(uint8_t* at, uint16_t value) {
    at[0] = (uint8_t)(value >> 8);
    at[1] = (uint8_t)(value & 0xFF);
}

uint16_t get16(const uint8_t* at) {
    return (uint16_t)(at[0] << 8 | at[1]);
}

// Waits until the socket is readable or writable, or the deadline passes
bool waitFor(int sock, bool forWrite, int64_t deadline) {
    int64_t left = deadline - esp_timer_get_time();
    if (left <= 0) return false;
    timeval timeout = {};
    timeout.tv_sec = (long)(left / 1000000);
    timeout.tv_usec = (long)(left % 1000000);
    fd_set set;
    FD_ZERO(&set);
    FD_SET(sock, &set);
    return select(sock + 1, forWrite ? nullptr : &set, forWrite ? &set : nullptr, nullptr, &timeout) > 0;
}

ModbusStatus sendAll(int sock, const uint8_t* data, size_t length, int64_t deadline) {
    size_t done = 0;
    while (done < length) {
        if (!waitFor(sock, true, deadline)) return MODBUS_TIMEOUT;
        int n = send(sock, data + done, length - done, 0);
        if (n > 0) done += (size_t)n;
        else if (errno != EAGAIN && errno != EWOULDBLOCK) return MODBUS_CLOSED;
    }
    return MODBUS_OK;
}

ModbusStatus receiveAll(int sock, uint8_t* data, size_t length, int64_t deadline) {
    size_t done = 0;
    while (done < length) {
        if (!waitFor(sock, false, deadline)) return MODBUS_TIMEOUT;
        int n = recv(sock, data + done, length - done, 0);
        if (n > 0) done += (size_t)n;
        else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) return MODBUS_CLOSED;
    }
    return MODBUS_OK;
}

}  // namespace

void modbusStatusText(ModbusStatus status, uint8_t exceptionCode, char* buf, size_t size) {
    switch (status) {
        case MODBUS_OK:             snprintf(buf, size, "OK"); break;
        case MODBUS_BAD_REQUEST:    snprintf(buf, size, "Modbus bad request"); break;
        case MODBUS_CONNECT_FAILED: snprintf(buf, size, "Modbus connect failed"); break;
        case MODBUS_TIMEOUT:        snprintf(buf, size, "Modbus timeout"); break;
        case MODBUS_CLOSED:         snprintf(buf, size, "Modbus connection closed"); break;
        case MODBUS_BAD_RESPONSE:   snprintf(buf, size, "Modbus bad response"); break;
        case MODBUS_EXCEPTION:      snprintf(buf, size, "Modbus error 0x%02X", exceptionCode); break;
    }
}

void modbusBuildRequest(uint8_t (&out)[MODBUS_REQUEST_BYTES], uint16_t transaction, uint8_t unit,
                        uint8_t function, uint16_t address, uint16_t count) {
    put16(out + 0, transaction);
    put16(out + 2, 0);              // protocol id
    put16(out + 4, 6);              // bytes that follow
    out[6] = unit;
    out[7] = function;
    put16(out + 8, address);
    put16(out + 10, count);
}

ModbusStatus modbusParseHeader(const uint8_t* header, uint16_t transaction, size_t& pduLength) {
    if (get16(header) != transaction || get16(header + 2) != 0) return MODBUS_BAD_RESPONSE;
    uint16_t length = get16(header + 4);        // unit id + PDU
    if (length < 3 || length > MODBUS_MAX_PDU_BYTES + 1) return MODBUS_BAD_RESPONSE;
    pduLength = length - 1;
    return MODBUS_OK;
}

ModbusStatus modbusParsePdu(const uint8_t* pdu, size_t length, uint8_t function, uint16_t count,
                            uint16_t* registers, uint8_t& exceptionCode) {
    if (length < 2) return MODBUS_BAD_RESPONSE;
    if (pdu[0] == (function | 0x80)) {
        if (length != 2) return MODBUS_BAD_RESPONSE;
        exceptionCode = pdu[1];
        return MODBUS_EXCEPTION;
    }
    size_t dataBytes = 2u * count;
    if (pdu[0] != function || pdu[1] != dataBytes || length != dataBytes + 2) return MODBUS_BAD_RESPONSE;
    for (uint16_t i = 0; i < count; i++) registers[i] = get16(pdu + 2 + 2 * i);
    return MODBUS_OK;
}

ModbusTcpClient::ModbusTcpClient(const char* ip, uint16_t port, uint8_t unit)
    : _port(port), _unit(unit) {
    strlcpy(_ip, ip, sizeof(_ip));
}

ModbusTcpClient::~ModbusTcpClient() {
    close();
}

void ModbusTcpClient::close() {
    if (_socket >= 0) ::close(_socket);
    _socket = -1;
}

ModbusStatus ModbusTcpClient::open(int64_t deadline) {
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(_port);
    if (_port == 0 || inet_pton(AF_INET, _ip, &address.sin_addr) != 1) return MODBUS_BAD_REQUEST;

    _socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (_socket < 0) return MODBUS_CONNECT_FAILED;
    // Non-blocking, so that connect() obeys the deadline
    fcntl(_socket, F_SETFL, fcntl(_socket, F_GETFL, 0) | O_NONBLOCK);

    if (connect(_socket, (sockaddr*)&address, sizeof(address)) == 0) return MODBUS_OK;
    int error = errno;
    if (error == EINPROGRESS && waitFor(_socket, true, deadline)) {
        socklen_t size = sizeof(error);
        if (getsockopt(_socket, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0) return MODBUS_OK;
    }
    close();
    return MODBUS_CONNECT_FAILED;
}

ModbusStatus ModbusTcpClient::exchange(uint8_t function, uint16_t address, uint16_t count,
                                       uint16_t* registers, int64_t deadline) {
    uint8_t request[MODBUS_REQUEST_BYTES];
    modbusBuildRequest(request, ++_transaction, _unit, function, address, count);
    ModbusStatus status = sendAll(_socket, request, sizeof(request), deadline);
    if (status != MODBUS_OK) return status;

    uint8_t header[MODBUS_HEADER_BYTES];
    status = receiveAll(_socket, header, sizeof(header), deadline);
    if (status != MODBUS_OK) return status;

    size_t pduLength = 0;
    status = modbusParseHeader(header, _transaction, pduLength);
    if (status != MODBUS_OK) return status;

    uint8_t pdu[MODBUS_MAX_PDU_BYTES];
    status = receiveAll(_socket, pdu, pduLength, deadline);
    if (status != MODBUS_OK) return status;
    return modbusParsePdu(pdu, pduLength, function, count, registers, _exceptionCode);
}

ModbusStatus ModbusTcpClient::read(uint8_t function, uint16_t address, uint16_t count,
                                   uint16_t* registers) {
    _exceptionCode = 0;
    if ((function != 3 && function != 4) || count < 1 || count > MODBUS_MAX_REGISTERS
        || !registers || (uint32_t)address + count > 0x10000) {
        return MODBUS_BAD_REQUEST;
    }
    int64_t deadline = esp_timer_get_time() + DEADLINE_US;
    bool reused = _socket >= 0;
    ModbusStatus status = reused ? MODBUS_OK : open(deadline);
    if (status != MODBUS_OK) return status;

    status = exchange(function, address, count, registers, deadline);
    if (status == MODBUS_CLOSED && reused) {        // idle connection was dropped: try once more
        close();
        status = open(deadline);
        if (status == MODBUS_OK) status = exchange(function, address, count, registers, deadline);
    }
    // After anything but a clean answer the byte stream may be out of step
    if (status != MODBUS_OK && status != MODBUS_EXCEPTION) close();
    return status;
}
