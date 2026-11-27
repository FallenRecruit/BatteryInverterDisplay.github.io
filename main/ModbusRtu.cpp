// ModbusRtu.cpp - Modbus RTU on UART1.
//
// Pins are from Waveshare's 05-RS485 example for this board. The board switches the RS485
// driver between sending and receiving by itself: there is no direction pin to control.
#include "ModbusRtu.h"

#include <string.h>
#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {

const uart_port_t RS485_UART = UART_NUM_1;
const int         RS485_TX_PIN = 16;
const int         RS485_RX_PIN = 15;
const int         RX_BUFFER_BYTES = 1024;
const size_t      RECEIVE_BYTES = MODBUS_RTU_MAX_FRAME + MODBUS_RTU_REQUEST_BYTES + 8;
const int64_t     REPLY_WAIT_US = 1000 * 1000;     // plus the time the bytes themselves take
const int64_t     BITS_PER_BYTE = 11;              // rounded up: start, 8 data, parity, stop
const TickType_t  GAP_TICKS = 2;                   // quiet time between frames, at least 10 ms
const TickType_t  READ_TICKS = 2;
const TickType_t  BUS_WAIT_TICKS = pdMS_TO_TICKS(4000);

SemaphoreHandle_t busMutex() {
    static SemaphoreHandle_t mutex = xSemaphoreCreateMutex();   // C++ makes this thread-safe
    return mutex;
}

// Call with the bus mutex held. Installs the driver once, then applies speed and parity.
bool setUpPort(uint32_t baud, uint8_t parity) {
    static bool installed = false;
    static uint32_t appliedBaud = 0;
    static uint8_t appliedParity = 0;
    if (installed && baud == appliedBaud && parity == appliedParity) return true;

    uart_config_t config = {};
    config.baud_rate = (int)baud;
    config.data_bits = UART_DATA_8_BITS;
    config.parity = parity == RTU_PARITY_EVEN ? UART_PARITY_EVEN
                  : parity == RTU_PARITY_ODD  ? UART_PARITY_ODD : UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_1;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.source_clk = UART_SCLK_DEFAULT;

    if (!installed) {
        if (uart_driver_install(RS485_UART, RX_BUFFER_BYTES, 0, 0, nullptr, 0) != ESP_OK) return false;
        installed = true;
    }
    if (uart_param_config(RS485_UART, &config) != ESP_OK) return false;
    if (uart_set_pin(RS485_UART, RS485_TX_PIN, RS485_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
        return false;
    appliedBaud = baud;
    appliedParity = parity;
    return true;
}

// True if the bytes from 'at' could be (the start of) the reply to the request
bool looksLikeReply(const uint8_t* at, size_t length, const uint8_t (&request)[MODBUS_RTU_REQUEST_BYTES]) {
    if (at[0] != request[0]) return false;
    if (length < 2) return true;
    if (at[1] == (request[1] | 0x80)) return true;
    uint16_t count = (uint16_t)(request[4] << 8 | request[5]);
    return at[1] == request[1] && (length < 3 || at[2] == (uint8_t)(2 * count));
}

}  // namespace

uint16_t modbusCrc16(const uint8_t* data, size_t length) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }
    return crc;
}

void modbusRtuBuildRequest(uint8_t (&out)[MODBUS_RTU_REQUEST_BYTES], uint8_t unit,
                           uint8_t function, uint16_t address, uint16_t count) {
    out[0] = unit;
    out[1] = function;
    out[2] = (uint8_t)(address >> 8);
    out[3] = (uint8_t)address;
    out[4] = (uint8_t)(count >> 8);
    out[5] = (uint8_t)count;
    uint16_t crc = modbusCrc16(out, 6);
    out[6] = (uint8_t)crc;
    out[7] = (uint8_t)(crc >> 8);
}

ModbusStatus modbusRtuParse(const uint8_t* received, size_t length,
                            const uint8_t (&request)[MODBUS_RTU_REQUEST_BYTES],
                            uint16_t* registers, uint8_t& exceptionCode) {
    uint16_t count = (uint16_t)(request[4] << 8 | request[5]);
    bool damaged = false;
    for (size_t start = 0; start < length; start++) {
        const uint8_t* at = received + start;
        size_t have = length - start;
        // our own request heard back: skip all of it
        size_t compare = have < MODBUS_RTU_REQUEST_BYTES ? have : MODBUS_RTU_REQUEST_BYTES;
        if (memcmp(at, request, compare) == 0) {
            if (compare < MODBUS_RTU_REQUEST_BYTES) return MODBUS_INCOMPLETE;
            start += MODBUS_RTU_REQUEST_BYTES - 1;
            continue;
        }
        if (!looksLikeReply(at, have, request)) continue;
        if (have < 3) return MODBUS_INCOMPLETE;
        size_t frame = (at[1] & 0x80) ? 5 : (size_t)(5 + 2 * count);     // with address and CRC
        if (have < frame) return MODBUS_INCOMPLETE;
        uint16_t sent = (uint16_t)(at[frame - 2] | at[frame - 1] << 8);
        if (modbusCrc16(at, frame - 2) != sent) {
            damaged = true;                    // a stray byte may have matched: keep looking
            continue;
        }
        return modbusParsePdu(at + 1, frame - 3, request[1], count, registers, exceptionCode);
    }
    return damaged ? MODBUS_BAD_CRC : MODBUS_INCOMPLETE;
}

ModbusStatus ModbusRtuClient::transact(const uint8_t (&request)[MODBUS_RTU_REQUEST_BYTES],
                                       uint16_t* registers) {
    vTaskDelay(GAP_TICKS);
    uart_flush_input(RS485_UART);              // anything left over is not our reply
    if (uart_write_bytes(RS485_UART, request, sizeof(request)) != (int)sizeof(request)
        || uart_wait_tx_done(RS485_UART, pdMS_TO_TICKS(500)) != ESP_OK) {
        return MODBUS_PORT_ERROR;
    }
    uint16_t count = (uint16_t)(request[4] << 8 | request[5]);
    int64_t replyBytes = 5 + 2 * count + (int64_t)sizeof(request);
    int64_t deadline = esp_timer_get_time() + REPLY_WAIT_US
                     + replyBytes * BITS_PER_BYTE * 1000000 / _baud;

    uint8_t received[RECEIVE_BYTES];
    size_t length = 0;
    ModbusStatus status = MODBUS_INCOMPLETE;
    while (esp_timer_get_time() < deadline && length < sizeof(received)) {
        size_t waiting = 0;
        uart_get_buffered_data_len(RS485_UART, &waiting);
        size_t room = sizeof(received) - length;
        size_t wanted = waiting == 0 ? 1 : (waiting < room ? waiting : room);
        int n = uart_read_bytes(RS485_UART, received + length, wanted, READ_TICKS);
        if (n < 0) return MODBUS_PORT_ERROR;
        if (n == 0) continue;
        length += (size_t)n;
        status = modbusRtuParse(received, length, request, registers, _exceptionCode);
        // a bad CRC may only be a false start: keep listening until the deadline
        if (status != MODBUS_INCOMPLETE && status != MODBUS_BAD_CRC) return status;
    }
    if (status == MODBUS_BAD_CRC) return MODBUS_BAD_CRC;
    // nothing, or only our own echo, is silence; anything else was an unusable reply
    bool onlyEcho = length == sizeof(request) && memcmp(received, request, length) == 0;
    return (length == 0 || onlyEcho) ? MODBUS_TIMEOUT : MODBUS_BAD_RESPONSE;
}

ModbusStatus ModbusRtuClient::read(uint8_t function, uint16_t address, uint16_t count,
                                   uint16_t* registers) {
    _exceptionCode = 0;
    if (_unit < 1 || _unit > 247 || !modbusReadArgumentsValid(function, address, count, registers)) {
        return MODBUS_BAD_REQUEST;
    }
    uint8_t request[MODBUS_RTU_REQUEST_BYTES];
    modbusRtuBuildRequest(request, _unit, function, address, count);

    SemaphoreHandle_t mutex = busMutex();
    if (!mutex || xSemaphoreTake(mutex, BUS_WAIT_TICKS) != pdTRUE) return MODBUS_PORT_ERROR;
    ModbusStatus status = setUpPort(_baud, _parity) ? transact(request, registers) : MODBUS_PORT_ERROR;
    xSemaphoreGive(mutex);
    return status;
}
