// ModbusClient.cpp - what TCP and RS485 share
#include "ModbusClient.h"
#include "ModbusRtu.h"
#include "ModbusTcp.h"

#include <stdio.h>

void modbusStatusText(ModbusStatus status, uint8_t exceptionCode, char* buf, size_t size) {
    switch (status) {
        case MODBUS_OK:             snprintf(buf, size, "OK"); break;
        case MODBUS_BAD_REQUEST:    snprintf(buf, size, "Modbus bad request"); break;
        case MODBUS_CONNECT_FAILED: snprintf(buf, size, "Modbus connect failed"); break;
        case MODBUS_TIMEOUT:        snprintf(buf, size, "Modbus timeout"); break;
        case MODBUS_CLOSED:         snprintf(buf, size, "Modbus connection closed"); break;
        case MODBUS_BAD_RESPONSE:   snprintf(buf, size, "Modbus bad response"); break;
        case MODBUS_EXCEPTION:      snprintf(buf, size, "Modbus error 0x%02X", exceptionCode); break;
        case MODBUS_BAD_CRC:        snprintf(buf, size, "Modbus CRC error"); break;
        case MODBUS_PORT_ERROR:     snprintf(buf, size, "RS485 port error"); break;
        case MODBUS_INCOMPLETE:     snprintf(buf, size, "Modbus incomplete reply"); break;
    }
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
    for (uint16_t i = 0; i < count; i++) {
        registers[i] = (uint16_t)(pdu[2 + 2 * i] << 8 | pdu[3 + 2 * i]);
    }
    return MODBUS_OK;
}

bool modbusReadArgumentsValid(uint8_t function, uint16_t address, uint16_t count,
                              const uint16_t* registers) {
    return (function == 3 || function == 4) && count >= 1 && count <= MODBUS_MAX_REGISTERS
        && registers && (uint32_t)address + count <= 0x10000;
}

ModbusClient* modbusCreateClient(const Settings& s) {
    if (s.modbusLink == MODBUS_LINK_RS485) {
        return new ModbusRtuClient(settingsRtuBaud(s.rtuBaud), s.rtuParity, s.modbusUnitId);
    }
    return new ModbusTcpClient(s.inverterIp, s.inverterPort, s.modbusUnitId);
}
