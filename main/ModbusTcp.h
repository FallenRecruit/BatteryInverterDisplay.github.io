// ModbusTcp.h - minimal Modbus TCP client
#pragma once

#include "ModbusClient.h"

const size_t MODBUS_REQUEST_BYTES = 12;
const size_t MODBUS_HEADER_BYTES  = 7;         // MBAP header

// ---- Framing (no networking) ----------------------------------------------

void modbusBuildRequest(uint8_t (&out)[MODBUS_REQUEST_BYTES], uint16_t transaction, uint8_t unit,
                        uint8_t function, uint16_t address, uint16_t count);

// Checks the 7-byte header and gives the number of PDU bytes that follow it
ModbusStatus modbusParseHeader(const uint8_t* header, uint16_t transaction, size_t& pduLength);

// ---- Client ----------------------------------------------------------------

class ModbusTcpClient : public ModbusClient {
public:
    ModbusTcpClient(const char* ip, uint16_t port, uint8_t unit);
    ~ModbusTcpClient() override;

    // Connects first if needed. The whole call has one 2 s deadline.
    ModbusStatus read(uint8_t function, uint16_t address, uint16_t count, uint16_t* registers) override;
    void close() override;
    bool needsWifi() const override { return true; }

private:
    ModbusStatus open(int64_t deadline);
    ModbusStatus exchange(uint8_t function, uint16_t address, uint16_t count,
                          uint16_t* registers, int64_t deadline);

    char     _ip[16];
    uint16_t _port;
    uint8_t  _unit;
    int      _socket = -1;
    uint16_t _transaction = 0;
};
