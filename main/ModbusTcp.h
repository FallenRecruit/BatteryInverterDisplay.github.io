// ModbusTcp.h - minimal Modbus TCP client: read holding (0x03) and input (0x04) registers
#pragma once

#include <stddef.h>
#include <stdint.h>

const size_t   MODBUS_REQUEST_BYTES = 12;
const size_t   MODBUS_HEADER_BYTES  = 7;       // MBAP header
const size_t   MODBUS_MAX_PDU_BYTES = 253;
const uint16_t MODBUS_MAX_REGISTERS = 125;

enum ModbusStatus : uint8_t {
    MODBUS_OK,
    MODBUS_BAD_REQUEST,      // arguments or IP address not usable
    MODBUS_CONNECT_FAILED,
    MODBUS_TIMEOUT,
    MODBUS_CLOSED,           // the other end closed the connection
    MODBUS_BAD_RESPONSE,     // reply failed a validity check
    MODBUS_EXCEPTION         // the device answered with an exception code
};

// Short text such as "Modbus error 0x0B"; fits InverterData::status
void modbusStatusText(ModbusStatus status, uint8_t exceptionCode, char* buf, size_t size);

// ---- Framing (no networking) ----------------------------------------------

void modbusBuildRequest(uint8_t (&out)[MODBUS_REQUEST_BYTES], uint16_t transaction, uint8_t unit,
                        uint8_t function, uint16_t address, uint16_t count);

// Checks the 7-byte header and gives the number of PDU bytes that follow it
ModbusStatus modbusParseHeader(const uint8_t* header, uint16_t transaction, size_t& pduLength);

// Checks the PDU and, on MODBUS_OK, fills 'count' registers
ModbusStatus modbusParsePdu(const uint8_t* pdu, size_t length, uint8_t function, uint16_t count,
                            uint16_t* registers, uint8_t& exceptionCode);

// ---- Client ----------------------------------------------------------------

// Use from one task only. Never call it from the LVGL task: read() can take 2 s.
class ModbusTcpClient {
public:
    ModbusTcpClient(const char* ip, uint16_t port, uint8_t unit);
    ~ModbusTcpClient();
    ModbusTcpClient(const ModbusTcpClient&) = delete;
    ModbusTcpClient& operator=(const ModbusTcpClient&) = delete;

    // Reads 'count' registers, connecting first if needed. The whole call has one
    // 2 s deadline. 'registers' is only meaningful when MODBUS_OK is returned.
    ModbusStatus read(uint8_t function, uint16_t address, uint16_t count, uint16_t* registers);

    uint8_t exceptionCode() const { return _exceptionCode; }
    void close();

private:
    ModbusStatus open(int64_t deadline);
    ModbusStatus exchange(uint8_t function, uint16_t address, uint16_t count,
                          uint16_t* registers, int64_t deadline);

    char     _ip[16];
    uint16_t _port;
    uint8_t  _unit;
    int      _socket = -1;
    uint16_t _transaction = 0;
    uint8_t  _exceptionCode = 0;
};
