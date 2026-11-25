#pragma once
// Клиент протокола usbmux. Служба Apple Mobile Device (ставится с iTunes) слушает
// 127.0.0.1:27015 и умеет пробрасывать TCP-соединение к порту на iPad по USB-кабелю.

#include <winsock2.h>

#include <cstdint>
#include <string>
#include <vector>

namespace usbmux {

constexpr uint16_t kDefaultPort = 27015;

struct Device {
    int id = 0;
    std::string connectionType;  // "USB" или "Network"
    std::string serial;
    int productId = 0;
};

// Список устройств, которые видит служба. false — служба недоступна (причина в err).
bool listDevices(uint16_t muxPort, std::vector<Device>& out, std::string& err);

// Соединение с портом приложения на устройстве. При успехе сокет — «прямой провод» к iPad.
// code: 0 — успех, 3 — порт закрыт (приложение не открыто), 2 — устройство пропало, -1 — нет ответа.
SOCKET connectToDevice(uint16_t muxPort, int deviceId, uint16_t devicePort, int& code, std::string& err);

std::string describeResult(int code);

}  // namespace usbmux
