// ModbusClient.h - reading holding (0x03) and input (0x04) registers, over TCP or RS485
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "Settings.h"

const size_t   MODBUS_MAX_PDU_BYTES = 253;
const uint16_t MODBUS_MAX_REGISTERS = 125;

enum ModbusStatus : uint8_t {
    MODBUS_OK,
    MODBUS_BAD_REQUEST,      // arguments or IP address not usable
    MODBUS_CONNECT_FAILED,
    MODBUS_TIMEOUT,
    MODBUS_CLOSED,           // the other end closed the connection (TCP)
    MODBUS_BAD_RESPONSE,     // reply failed a validity check
    MODBUS_EXCEPTION,        // the device answered with an exception code
    MODBUS_BAD_CRC,          // RS485: damaged reply, often the wrong speed or parity
    MODBUS_PORT_ERROR,       // RS485: the serial port could not be set up or used
    MODBUS_INCOMPLETE        // RS485 parser only: more bytes are needed
};

// Short text such as "Modbus error 0x0B"; fits InverterData::status
void modbusStatusText(ModbusStatus status, uint8_t exceptionCode, char* buf, size_t size);

// The reply without any TCP or RS485 wrapping. On MODBUS_OK fills 'count' registers.
ModbusStatus modbusParsePdu(const uint8_t* pdu, size_t length, uint8_t function, uint16_t count,
                            uint16_t* registers, uint8_t& exceptionCode);

bool modbusReadArgumentsValid(uint8_t function, uint16_t address, uint16_t count,
                              const uint16_t* registers);

// Use each client from one task only. Never call it from the LVGL task: read() can take seconds.
class ModbusClient {
public:
    ModbusClient() = default;
    virtual ~ModbusClient() {}
    ModbusClient(const ModbusClient&) = delete;
    ModbusClient& operator=(const ModbusClient&) = delete;

    // Reads 'count' registers. 'registers' is only meaningful when MODBUS_OK is returned.
    virtual ModbusStatus read(uint8_t function, uint16_t address, uint16_t count,
                              uint16_t* registers) = 0;
    virtual void close() {}
    virtual bool needsWifi() const = 0;

    uint8_t exceptionCode() const { return _exceptionCode; }

protected:
    uint8_t _exceptionCode = 0;
};

// The client for the saved connection type. The caller owns it. Never returns nullptr.
ModbusClient* modbusCreateClient(const Settings& s);
