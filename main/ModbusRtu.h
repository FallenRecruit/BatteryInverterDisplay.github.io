// ModbusRtu.h - Modbus RTU on the board's RS485 port
#pragma once

#include "ModbusClient.h"

const size_t MODBUS_RTU_REQUEST_BYTES = 8;
const size_t MODBUS_RTU_MAX_FRAME = 256;

// ---- Framing (no hardware) ------------------------------------------------

uint16_t modbusCrc16(const uint8_t* data, size_t length);   // sent low byte first

void modbusRtuBuildRequest(uint8_t (&out)[MODBUS_RTU_REQUEST_BYTES], uint8_t unit,
                           uint8_t function, uint16_t address, uint16_t count);

// Looks for the reply to 'request' in everything received so far. An echo of the request
// and stray bytes before the reply are skipped. MODBUS_INCOMPLETE = keep receiving.
ModbusStatus modbusRtuParse(const uint8_t* received, size_t length,
                            const uint8_t (&request)[MODBUS_RTU_REQUEST_BYTES],
                            uint16_t* registers, uint8_t& exceptionCode);

// ---- Client ----------------------------------------------------------------

// All clients share the one serial port; a mutex keeps their transactions apart
class ModbusRtuClient : public ModbusClient {
public:
    ModbusRtuClient(uint32_t baud, uint8_t parity, uint8_t unit)
        : _baud(baud), _parity(parity), _unit(unit) {}

    ModbusStatus read(uint8_t function, uint16_t address, uint16_t count, uint16_t* registers) override;
    bool needsWifi() const override { return false; }

private:
    ModbusStatus transact(const uint8_t (&request)[MODBUS_RTU_REQUEST_BYTES], uint16_t* registers);

    uint32_t _baud;
    uint8_t  _parity;      // RtuParity
    uint8_t  _unit;
};
