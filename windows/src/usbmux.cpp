#include "usbmux.h"

#include "net.h"
#include "plist.h"

namespace usbmux {
namespace {

constexpr uint32_t kProtoVersionPlist = 1;
constexpr uint32_t kMessagePlist = 8;
constexpr uint32_t kMaxMessage = 4u << 20;
uint32_t g_tag = 1;  // используется только потоком сессии

plist::DictWriter baseMessage(const char* type) {
    plist::DictWriter w;
    w.str("BundleID", "com.combopad.pc")
        .str("ClientVersionString", "ComboPad-0.1")
        .str("MessageType", type)
        .str("ProgName", "ComboPad")
        .integer("kLibUSBMuxVersion", 3);
    return w;
}

bool sendMessage(SOCKET s, const std::string& xml) {
    uint32_t header[4] = {static_cast<uint32_t>(16 + xml.size()), kProtoVersionPlist, kMessagePlist, g_tag++};
    return net::sendAll(s, header, sizeof header) && net::sendAll(s, xml.data(), xml.size());
}

bool readMessage(SOCKET s, plist::Value& out, int timeoutMs, std::string& err) {
    uint32_t header[4];
    if (!net::recvExact(s, header, sizeof header, timeoutMs)) {
        err = "служба не ответила";
        return false;
    }
    if (header[0] < 16 || header[0] > kMaxMessage) {
        err = "неверная длина ответа службы";
        return false;
    }
    std::string body(header[0] - 16, '\0');
    if (!body.empty() && !net::recvExact(s, body.data(), body.size(), timeoutMs)) {
        err = "ответ службы оборван";
        return false;
    }
    if (header[2] != kMessagePlist) {
        err = "неподдерживаемый тип ответа службы: " + std::to_string(header[2]);
        return false;
    }
    if (body.rfind("bplist00", 0) == 0) {
        err = "служба ответила двоичным plist — не поддерживается";
        return false;
    }
    return plist::parseXml(body, out, err);
}

int resultNumber(const plist::Value& v) {
    const plist::Value* type = v.get("MessageType");
    if (!type || type->asString() != "Result") return -1;
    const plist::Value* n = v.get("Number");
    return n ? static_cast<int>(n->asInt(-1)) : -1;
}

void addDevice(const plist::Value& entry, std::vector<Device>& out) {
    const plist::Value* props = entry.get("Properties");
    const plist::Value* idv = entry.get("DeviceID");
    if (!idv && props) idv = props->get("DeviceID");
    if (!idv) return;
    Device d;
    d.id = static_cast<int>(idv->asInt());
    if (props) {
        if (const plist::Value* c = props->get("ConnectionType")) d.connectionType = c->asString();
        if (const plist::Value* sn = props->get("SerialNumber")) d.serial = sn->asString();
        if (const plist::Value* pid = props->get("ProductID")) d.productId = static_cast<int>(pid->asInt());
    }
    for (const Device& e : out)
        if (e.id == d.id) return;
    out.push_back(d);
}

}  // namespace

std::string describeResult(int code) {
    switch (code) {
        case 0: return "успех";
        case 1: return "служба не поняла команду";
        case 2: return "устройство отключилось";
        case 3: return "приложение ComboPad на iPad не открыто";
        case 6: return "неподдерживаемая версия протокола службы";
        default: return "код " + std::to_string(code);
    }
}

bool listDevices(uint16_t muxPort, std::vector<Device>& out, std::string& err) {
    out.clear();
    SOCKET s = net::connectTcp("127.0.0.1", muxPort, 700, err);
    if (s == INVALID_SOCKET) {
        err = "служба Apple Mobile Device недоступна (" + err + ")";
        return false;
    }

    bool ok = false;
    if (sendMessage(s, baseMessage("ListDevices").finish())) {
        plist::Value resp;
        if (readMessage(s, resp, 2000, err)) {
            if (const plist::Value* list = resp.get("DeviceList")) {
                for (const plist::Value& e : list->array) addDevice(e, out);
                ok = true;
            } else {
                err = "ListDevices не поддерживается (" + describeResult(resultNumber(resp)) + ")";
            }
        }
    } else {
        err = "не удалось отправить запрос службе";
    }
    net::closeSocket(s);
    if (ok) return true;

    // Запасной путь: Listen. Служба сразу присылает Attached для каждого подключённого устройства.
    std::string err2;
    s = net::connectTcp("127.0.0.1", muxPort, 700, err2);
    if (s == INVALID_SOCKET) return false;
    if (sendMessage(s, baseMessage("Listen").finish())) {
        plist::Value resp;
        if (readMessage(s, resp, 2000, err2) && resultNumber(resp) == 0) {
            ok = true;
            for (;;) {
                plist::Value ev;
                std::string e3;
                if (!readMessage(s, ev, 300, e3)) break;  // 300 мс тишины — список собран
                const plist::Value* type = ev.get("MessageType");
                if (type && type->asString() == "Attached") addDevice(ev, out);
            }
        } else {
            err += "; Listen: " + (err2.empty() ? describeResult(resultNumber(resp)) : err2);
        }
    }
    net::closeSocket(s);
    return ok;
}

SOCKET connectToDevice(uint16_t muxPort, int deviceId, uint16_t devicePort, int& code, std::string& err) {
    code = -1;
    SOCKET s = net::connectTcp("127.0.0.1", muxPort, 700, err);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    // Порт передаётся в сетевом порядке байт (так устроен протокол).
    const uint16_t portBE = static_cast<uint16_t>(((devicePort & 0xFF) << 8) | (devicePort >> 8));
    plist::DictWriter w = baseMessage("Connect");
    w.integer("DeviceID", deviceId).integer("PortNumber", portBE);

    plist::Value resp;
    if (!sendMessage(s, w.finish()) || !readMessage(s, resp, 3000, err)) {
        net::closeSocket(s);
        return INVALID_SOCKET;
    }
    code = resultNumber(resp);
    if (code != 0) {
        err = describeResult(code);
        net::closeSocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

}  // namespace usbmux
