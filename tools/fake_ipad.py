#!/usr/bin/env python3
"""Имитатор iPad для проверки ComboPad на Windows без настоящего iPad.

Режимы:
  tcp     — изображает приложение на iPad: слушает 127.0.0.1:47800.
            Запуск ПК-части:  ComboPad.exe --dry-run --tcp 127.0.0.1
  usbmux  — изображает службу Apple Mobile Device на 127.0.0.1:27016
            и приложение на «подключённом» iPad.
            Запуск ПК-части:  ComboPad.exe --dry-run --usbmux-port 27016

Сценарий: приветствие, пинг, штрих с нажимом и наклоном, штрих ластиком,
сочетания клавиш, неизвестное сообщение, «Move без Down», двойной «Up».
"""
import argparse
import hashlib
import hmac
import math
import os
import plistlib
import socket
import struct
import sys
import threading
import time

HELLO, DISPLAY, PEN, ACTION, PING, PONG = 0x01, 0x02, 0x10, 0x20, 0x30, 0x31
TOUCH, APP_INFO = 0x11, 0x46
VIDEO_CONTROL, KEY_REQUEST, DISPLAY_REQUEST = 0x03, 0x04, 0x05
PAIR_INFO, AUTH_HELLO, AUTH_PROOF, AUTH_OK = 0x06, 0x07, 0x08, 0x09
PAIR_REQUEST, PAIR_COMMIT, PAIR_NONCE, PAIR_REVEAL, PAIR_SECRET, PAIR_CANCEL = range(0x0A, 0x10)
DISPLAY_TEST = False
PAIR_IP = None
TEST_SECRET = bytes(range(32))
TEST_ID = "FAKE-IPAD-0001"


def hmac256(key, data):
    return hmac.new(key, data, hashlib.sha256).digest()


class SecureSock:
    """Шифрованный канал как на iPad: AES-256-GCM, nonce = 4 нуля + номер сообщения, AAD = тип."""

    def __init__(self, sock, send_key, recv_key):
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM
        self.sock = sock
        self.tx = AESGCM(send_key)
        self.rx = AESGCM(recv_key)
        self.txc = 0
        self.rxc = 0

    def settimeout(self, t):
        self.sock.settimeout(t)

    def sendall(self, data):  # одно сообщение целиком
        t, f, ln = struct.unpack_from("<BBI", data)
        nonce = b"\0" * 4 + struct.pack(">Q", self.txc)
        self.txc += 1
        enc = self.tx.encrypt(nonce, data[6:6 + ln], bytes([t]))
        self.sock.sendall(struct.pack("<BBI", t, f | 1, len(enc)) + enc)

    def read_frame(self):
        t, f, ln = struct.unpack("<BBI", read_exact(self.sock, 6))
        data = read_exact(self.sock, ln)
        assert f & 1, "ПК прислал по Wi-Fi незашифрованное сообщение"
        nonce = b"\0" * 4 + struct.pack(">Q", self.rxc)
        self.rxc += 1
        return t, self.rx.decrypt(nonce, data, bytes([t]))
VIDEO_FORMAT, VIDEO_FRAME, CURSOR_SHAPE, CURSOR_POS, VIDEO_STATUS = 0x40, 0x41, 0x42, 0x43, 0x44
VIDEO_SECONDS = 0
VIDEO_DUMP = None
VIDEO_W, VIDEO_H, VIDEO_FPS = 1376, 1032, 30
HOVER, DOWN, MOVE, UP, CANCEL, HOVER_EXIT = range(6)
CTRL, SHIFT, ALT = 1, 2, 4


def log(*a):
    print("[имитатор]", *a, flush=True)


def frame(t, payload=b""):
    return struct.pack("<BBI", t, 0, len(payload)) + payload


def s16(s):
    b = s.encode()
    return struct.pack("<H", len(b)) + b


_seq = 0


def pen(phase, x, y, p=0.0, alt=math.pi / 3, az=0.0, roll=0.0, z=0.0, buttons=0):
    global _seq
    _seq += 1
    payload = struct.pack("<IQBB7f", _seq, int(time.monotonic() * 1e6), phase, buttons,
                          x, y, p, alt, az, roll, z)
    assert len(payload) == 42
    return frame(PEN, payload)


def action(kind, mods, vk):
    return frame(ACTION, struct.pack("<BBH", kind, mods, vk))


def read_exact(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("соединение закрыто")
        buf += chunk
    return buf


def read_frame(sock):
    if isinstance(sock, SecureSock):
        return sock.read_frame()
    t, _flags, ln = struct.unpack("<BBI", read_exact(sock, 6))
    return t, read_exact(sock, ln)


def play_ipad(sock):
    """Сценарий «приложения на iPad» поверх уже установленного соединения."""
    sock.settimeout(5)
    sock.sendall(frame(HELLO, struct.pack("<H", 1) + s16("Имитатор iPad")))

    got_hello = got_display = False
    while not (got_hello and got_display):
        t, p = read_frame(sock)
        if t == HELLO:
            ver = struct.unpack_from("<H", p)[0]
            (n,) = struct.unpack_from("<H", p, 2)
            log(f"ПК: Hello, версия {ver}, имя «{p[4:4 + n].decode()}»")
            got_hello = True
        elif t == DISPLAY:
            w, h, n = struct.unpack_from("<IIH", p)
            log(f"ПК: DisplayConfig {w}×{h} «{p[10:10 + n].decode()}»")
            got_display = True

    t0 = int(time.monotonic() * 1e6)
    sock.sendall(frame(PING, struct.pack("<Q", t0)))
    while True:
        t, p = read_frame(sock)
        if t == PONG:
            break
        # Раньше Pong может прийти AppInfo (активная программа на ПК) — это нормально.
        assert t in (APP_INFO, DISPLAY, VIDEO_STATUS), f"неожиданное сообщение {t:#x} вместо Pong"
    assert struct.unpack("<Q", p)[0] == t0, "Pong не совпал"
    log("пинг-понг: OK")

    if PAIR_IP is not None:
        sock.sendall(frame(PAIR_INFO, TEST_SECRET + s16(TEST_ID) + s16(PAIR_IP)))
        log(f"привязка для Wi-Fi отправлена (адрес {PAIR_IP})")

    # Штрих: наведение -> касание -> дуга с нарастающим нажимом -> отрыв -> выход из зоны.
    for i in range(3):
        sock.sendall(pen(HOVER, 0.30 + i * 0.01, 0.50, z=0.5 - i * 0.1))
    sock.sendall(pen(DOWN, 0.33, 0.50, p=0.10, alt=math.radians(60), az=math.radians(-45), roll=math.radians(30)))
    for i in range(1, 11):
        a = i / 10 * math.pi
        sock.sendall(pen(MOVE, 0.33 + i * 0.03, 0.50 - 0.15 * math.sin(a), p=i / 10,
                         alt=math.radians(60), az=math.radians(-45), roll=math.radians(30 + i * 20)))
    sock.sendall(pen(UP, 0.63, 0.50))
    sock.sendall(pen(HOVER, 0.64, 0.49, z=0.2))
    sock.sendall(pen(HOVER_EXIT, 0.64, 0.49))

    # Ластик (двойной тап на Pencil): наведение с флагом ластика, касание, движение, отрыв.
    sock.sendall(pen(HOVER, 0.2, 0.8, buttons=1))
    sock.sendall(pen(DOWN, 0.2, 0.8, p=0.5, buttons=1))
    sock.sendall(pen(MOVE, 0.25, 0.8, p=0.6, buttons=1))
    sock.sendall(pen(UP, 0.25, 0.8, buttons=1))
    sock.sendall(pen(HOVER_EXIT, 0.25, 0.8))

    # Сочетания клавиш: Ctrl+Z, удержание Пробела.
    sock.sendall(action(0, CTRL, 0x5A))
    sock.sendall(action(1, 0, 0x20))
    sock.sendall(action(2, 0, 0x20))

    # Жест двумя пальцами (разведение — масштаб холста), затем один палец поднят,
    # а второй «потерялся» — ПК должен поднять его сам.
    def touch(contacts):
        body = struct.pack("<B", len(contacts)) + b"".join(
            struct.pack("<IBff", cid, ph, x, y) for cid, ph, x, y in contacts)
        return frame(TOUCH, body)
    sock.sendall(touch([(101, 1, 0.40, 0.5), (102, 1, 0.60, 0.5)]))
    for i in range(1, 4):
        sock.sendall(touch([(101, 2, 0.40 - 0.02 * i, 0.5), (102, 2, 0.60 + 0.02 * i, 0.5)]))
    sock.sendall(touch([(101, 3, 0.34, 0.5), (102, 2, 0.66, 0.5)]))
    sock.sendall(touch([]))

    # Неизвестное сообщение от «будущей версии» должно игнорироваться.
    sock.sendall(frame(0x7F, b"\x01\x02\x03"))

    # Move без Down (потерянное событие) и двойной Up — ПК должен сам навести порядок.
    sock.sendall(pen(MOVE, 0.9, 0.9, p=0.3))
    sock.sendall(pen(UP, 0.9, 0.9))
    sock.sendall(pen(UP, 0.9, 0.9))

    if DISPLAY_TEST:
        display_test(sock)
    if VIDEO_SECONDS > 0:
        video_test(sock, VIDEO_SECONDS)

    # Обрыв посреди штриха: ПК должен сам «поднять» перо и отпустить клавиши.
    sock.sendall(action(1, ALT, 0x12))
    sock.sendall(pen(DOWN, 0.5, 0.5, p=0.4))
    time.sleep(0.5)
    log("сценарий отправлен, обрываю соединение посреди штриха")


def nal_types(data):
    out = []
    i = 0
    while i + 3 < len(data):
        if data[i] == 0 and data[i + 1] == 0 and data[i + 2] == 1:
            out.append(data[i + 3] & 0x1F)
            i += 3
        else:
            i += 1
    return out


def display_test(sock):
    """Попросить второй монитор 2752×2064 и дождаться ответа ПК (готов / ошибка / подготовка)."""
    sock.sendall(frame(DISPLAY_REQUEST, struct.pack("<BHHBHB", 1, 2752, 2064, 60, 200, 0)))
    log("монитор: запрошен второй монитор 2752×2064@60, масштаб 200%, справа")
    sock.settimeout(1.0)
    start = time.monotonic()
    got = None
    display_cfg = None
    last_ping = 0
    while time.monotonic() - start < 8 and got is None:
        now = time.monotonic()
        if now - last_ping > 0.8:
            sock.sendall(frame(PING, struct.pack("<Q", int(now * 1e6))))
            last_ping = now
        try:
            t, p = read_frame(sock)
        except socket.timeout:
            continue
        if t == VIDEO_STATUS:
            code = p[0]
            (n,) = struct.unpack_from("<H", p, 1)
            msg = p[3:3 + n].decode()
            log(f"монитор: ПК сообщает (код {code}): {msg}")
            if code == 1:
                got = ("ошибка", msg)
        elif t == DISPLAY:
            w, h = struct.unpack_from("<II", p)
            display_cfg = (w, h)
            if (w, h) == (2752, 2064):
                got = ("готов", f"{w}×{h}")
    sock.sendall(frame(DISPLAY_REQUEST, struct.pack("<BHHBHB", 0, 2752, 2064, 60, 200, 0)))
    sock.settimeout(5)
    assert got is not None, f"ПК не ответил на запрос монитора (последний DisplayConfig: {display_cfg})"
    log(f"монитор: OK — {got[0]}: {got[1]}")


def video_test(sock, seconds):
    """Запросить видео, принять кадры, запросить опорный кадр, выключить видео."""
    sock.sendall(frame(VIDEO_CONTROL, struct.pack("<BHHBI", 1, VIDEO_W, VIDEO_H, VIDEO_FPS, 20000)))
    log(f"видео: запрошено {VIDEO_W}×{VIDEO_H}, {VIDEO_FPS} к/с, на {seconds} с")
    stats = {"format": 0, "frames": 0, "key": 0, "bytes": 0, "cursor_shape": 0, "cursor_pos": 0}
    dump = open(VIDEO_DUMP, "wb") if VIDEO_DUMP else None
    first_frame_has_sps = None
    key_after_request = False
    requested_at = None
    start = time.monotonic()
    last_ping = 0
    sock.settimeout(1.0)
    while time.monotonic() - start < seconds:
        now = time.monotonic()
        if now - last_ping > 0.8:
            sock.sendall(frame(PING, struct.pack("<Q", int(now * 1e6))))
            last_ping = now
        if requested_at is None and now - start > seconds / 2:
            sock.sendall(frame(KEY_REQUEST))
            requested_at = now
            log("видео: запрошен опорный кадр")
        try:
            t, p = read_frame(sock)
        except socket.timeout:
            continue
        if t == VIDEO_FORMAT:
            codec, w, h, sw, sh = struct.unpack_from("<BHHHH", p)
            n1 = struct.unpack_from("<H", p, 9)[0]
            cap = p[11:11 + n1].decode()
            n2 = struct.unpack_from("<H", p, 11 + n1)[0]
            enc = p[13 + n1:13 + n1 + n2].decode()
            log(f"видео: формат {w}×{h} (экран {sw}×{sh}), захват «{cap}», кодировщик «{enc}»")
            assert codec == 1 and w <= VIDEO_W and h <= VIDEO_H and w % 2 == 0 and h % 2 == 0
            stats["format"] += 1
        elif t == VIDEO_FRAME:
            no, ts, flags = struct.unpack_from("<IQB", p)
            data = p[13:]
            types = nal_types(data)
            if first_frame_has_sps is None:
                first_frame_has_sps = 7 in types and 8 in types and 5 in types
            if flags & 1:
                stats["key"] += 1
                assert 5 in types, "флаг опорного кадра без IDR"
                if requested_at is not None:
                    key_after_request = True
            stats["frames"] += 1
            stats["bytes"] += len(data)
            if dump:
                dump.write(data)
        elif t == CURSOR_SHAPE:
            w, h, hx, hy = struct.unpack_from("<HHHH", p)
            assert len(p) == 8 + w * h * 4, "размер картинки курсора не совпал"
            stats["cursor_shape"] += 1
        elif t == CURSOR_POS:
            stats["cursor_pos"] += 1
        elif t == VIDEO_STATUS:
            code = p[0]
            (n,) = struct.unpack_from("<H", p, 1)
            msg = p[3:3 + n].decode()
            if code:
                log(f"видео: ОШИБКА от ПК: {msg}")
    if dump:
        dump.close()

    sock.sendall(frame(VIDEO_CONTROL, struct.pack("<BHHBI", 0, VIDEO_W, VIDEO_H, VIDEO_FPS, 20000)))
    time.sleep(0.3)
    sock.settimeout(0.3)
    late = 0
    try:
        while True:
            t, _ = read_frame(sock)
            late += t == VIDEO_FRAME
    except socket.timeout:
        pass
    # После выключения ещё 0.6 с проверяем тишину.
    sock.settimeout(0.6)
    after = 0
    try:
        while True:
            t, _ = read_frame(sock)
            after += t == VIDEO_FRAME
    except socket.timeout:
        pass
    sock.settimeout(5)

    log(f"видео: кадров {stats['frames']} (опорных {stats['key']}), "
        f"{stats['bytes'] * 8 / seconds / 1e6:.1f} Мбит/с, курсор: картинок {stats['cursor_shape']}, "
        f"положений {stats['cursor_pos']}")
    assert stats["format"] >= 1, "не пришёл VideoFormat"
    assert stats["frames"] >= seconds * 10, "слишком мало кадров"
    assert first_frame_has_sps, "первый кадр должен содержать SPS, PPS и IDR"
    assert key_after_request, "после запроса не пришёл опорный кадр"
    assert after == 0, f"после выключения видео пришло ещё {after} кадров"
    log("видео: OK (выключение тоже работает)")


def dns_name(name):
    return b"".join(bytes([len(p.encode())]) + p.encode() for p in name.split(".") if p) + b"\0"


def mdns_responder(udp_port, tcp_port, pair_wanted):
    """Отвечает на поиск «_combopad._tcp.local», как Bonjour на iPad (с записью TXT: id и pair)."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", udp_port))
    svc, inst, host = "_combopad._tcp.local", "Fake iPad._combopad._tcp.local", "fake-ipad.local"

    def rr(name, rtype, rdata):
        return dns_name(name) + struct.pack(">HHIH", rtype, 1, 120, len(rdata)) + rdata

    txt = b"".join(bytes([len(x)]) + x for x in
                   (f"id={TEST_ID}".encode(), f"pair={1 if pair_wanted else 0}".encode(), b"v=2"))
    while True:
        data, addr = s.recvfrom(2048)
        answer = rr(svc, 12, dns_name(inst))
        extra = (rr(inst, 33, struct.pack(">HHH", 0, 0, tcp_port) + dns_name(host)) +
                 rr(inst, 16, txt) + rr(host, 1, bytes([127, 0, 0, 1])))
        header = data[:2] + struct.pack(">HHHHH", 0x8400, 0, 1, 0, 3)
        s.sendto(header + answer + extra, addr)
        log(f"mDNS: ответил на поиск iPad в сети (pair={1 if pair_wanted else 0})")


def pair_by_code(conn, variant):
    """Привязка по коду со стороны iPad. variant: ok, bad (подменённое число), cancel (на iPad «Отмена»),
    reject (ждём «Нет» на ПК). True — секрет отправлен."""
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    t, p = read_frame(conn)
    assert t == PAIR_REQUEST, f"ожидался PairRequest, пришло {t:#x}"
    pk_p = p[:65]
    (n,) = struct.unpack_from("<H", p, 65)
    pc_name = p[67:67 + n].decode()
    assert pk_p[0] == 4 and len(pk_p) == 65, "ключ ПК не в формате X9.63"
    priv = ec.generate_private_key(ec.SECP256R1())
    pk_i = priv.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    n_i = os.urandom(16)
    conn.sendall(frame(PAIR_COMMIT, pk_i + hmac256(n_i, b"combopad-commit" + pk_i + pk_p)))
    t, p = read_frame(conn)
    assert t == PAIR_NONCE, f"ожидался PairNonce, пришло {t:#x}"
    n_p = p[:16]
    if variant == "bad":
        # Посредник пытается подогнать код: раскрывает не то число, которым обязался.
        conn.sendall(frame(PAIR_REVEAL, os.urandom(16)))
        try:
            t, _ = read_frame(conn)
            assert False, f"ПК продолжил привязку после подмены (тип {t:#x})"
        except (ConnectionError, socket.timeout, OSError):
            log("привязка: ПК заметил подмену и закрыл соединение — OK")
        return False
    conn.sendall(frame(PAIR_REVEAL, n_i))
    z = priv.exchange(ec.ECDH(), ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), pk_p))
    tr = pk_i + pk_p + n_i + n_p
    code = int.from_bytes(hashlib.sha256(b"combopad-code" + tr).digest()[:4], "big") % 1000000
    log(f"привязка: ПК «{pc_name}», код на iPad {code // 1000:03d} {code % 1000:03d}")
    if variant == "cancel":
        conn.sendall(frame(PAIR_CANCEL, s16("коды не совпали")))
        try:
            t, _ = read_frame(conn)
            assert False, f"ПК продолжил после отмены на iPad (тип {t:#x})"
        except (ConnectionError, socket.timeout, OSError):
            log("привязка: отмена на iPad — ПК закрыл соединение — OK")
        return False
    if variant == "reject":
        t, p = read_frame(conn)
        assert t == PAIR_CANCEL, f"ожидался отказ ПК, пришло {t:#x}"
        log(f"привязка: ПК отказал ({p[2:].decode()}) — OK")
        return False
    key = hmac256(z, b"combopad-pair-key" + tr)
    sealed = AESGCM(key).encrypt(b"\0" * 12, TEST_SECRET + s16(TEST_ID), bytes([PAIR_SECRET]))
    conn.sendall(frame(PAIR_SECRET, sealed))
    log("привязка: на iPad нажато «Код совпадает», секрет отправлен зашифрованным")
    return True


def serve_wifi(port, mdns_port, mode):
    """iPad по Wi-Fi: сначала проверка «свой — чужой», потом всё зашифровано.
    mode: ok — настоящий iPad; wrong — чужой iPad без секрета; plain — без защиты вообще;
    pair* — iPad ждёт привязки по коду (pair, pair-bad, pair-cancel, pair-reject)."""
    pairing = mode.startswith("pair")
    if mdns_port:
        threading.Thread(target=mdns_responder, args=(mdns_port, port, pairing), daemon=True).start()
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(1)
    log(f"Wi-Fi iPad ({mode}) ждёт ПК на 127.0.0.1:{port}")
    conn, _ = srv.accept()
    with conn:
        conn.settimeout(5)
        if mode == "plain":
            # Чужое устройство без защиты: сразу шлёт Hello и перо — ПК не должен это принять.
            conn.sendall(frame(HELLO, struct.pack("<H", 2) + s16("Чужой")))
            conn.sendall(pen(DOWN, 0.5, 0.5, p=0.5))
            try:
                t, _ = read_frame(conn)
                assert False, f"ПК ответил незащищённому устройству (тип {t:#x})"
            except (ConnectionError, socket.timeout, OSError):
                log("Wi-Fi: ПК отказался говорить без защиты — OK")
            return
        nonce_i = os.urandom(16)
        conn.sendall(frame(AUTH_HELLO, nonce_i + s16(TEST_ID) + bytes([1 if pairing else 0]) + s16("Имитатор iPad")))
        if pairing:
            conn.settimeout(15)
            variant = {"pair": "ok", "pair-bad": "bad", "pair-cancel": "cancel", "pair-reject": "reject"}[mode]
            if not pair_by_code(conn, variant):
                return
            mode = "ok"
        t, p = read_frame(conn)
        assert t == AUTH_PROOF, f"ожидалось доказательство ПК, пришло {t:#x}"
        nonce_p, mac = p[:16], p[16:48]
        secret = TEST_SECRET if mode == "ok" else os.urandom(32)
        if mode == "ok":
            assert hmac.compare_digest(mac, hmac256(secret, b"combopad-pc" + nonce_i + nonce_p)), "ПК не знает секрет"
            log("Wi-Fi: ПК доказал знание секрета")
        conn.sendall(frame(AUTH_OK, hmac256(secret, b"combopad-ipad" + nonce_p + nonce_i)))
        if mode == "wrong":
            try:
                conn.sendall(pen(DOWN, 0.5, 0.5, p=0.5))
                t, _ = read_frame(conn)
                assert False, f"ПК принял чужой iPad (тип {t:#x})"
            except (ConnectionError, socket.timeout, OSError):
                log("Wi-Fi: ПК не пустил чужой iPad — OK")
            return
        k_pc = hmac256(secret, b"combopad-key-pc" + nonce_i + nonce_p)
        k_ipad = hmac256(secret, b"combopad-key-ipad" + nonce_i + nonce_p)
        log("Wi-Fi: проверка пройдена, дальше всё зашифровано")
        play_ipad(SecureSock(conn, send_key=k_ipad, recv_key=k_pc))
    srv.close()


def serve_tcp(port):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(1)
    log(f"жду ПК на 127.0.0.1:{port}")
    conn, _ = srv.accept()
    with conn:
        play_ipad(conn)
    srv.close()


def mux_reply(conn, tag, obj):
    body = plistlib.dumps(obj, fmt=plistlib.FMT_XML)
    conn.sendall(struct.pack("<IIII", 16 + len(body), 1, 8, tag) + body)


def serve_usbmux(port, device_port, refuse_first, no_list):
    device = {"DeviceID": 7, "MessageType": "Attached",
              "Properties": {"ConnectionType": "USB", "DeviceID": 7,
                             "SerialNumber": "00008132-FAKE0000", "ProductID": 0x12AB}}
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(4)
    log(f"служба usbmux на 127.0.0.1:{port}")
    refused = 0
    while True:
        conn, _ = srv.accept()
        length, version, msg, tag = struct.unpack("<IIII", read_exact(conn, 16))
        body = read_exact(conn, length - 16)
        assert version == 1 and msg == 8, f"неверный заголовок: {version} {msg}"
        req = plistlib.loads(body)  # заодно проверяем, что XML от ПК корректный
        mt = req["MessageType"]
        assert req.get("ProgName") == "ComboPad" and req.get("kLibUSBMuxVersion") == 3
        if mt == "ListDevices":
            if no_list:
                log("ListDevices -> отказ (проверяем запасной путь Listen)")
                mux_reply(conn, tag, {"MessageType": "Result", "Number": 1})
            else:
                log("ListDevices -> 1 устройство")
                mux_reply(conn, tag, {"DeviceList": [device]})
            conn.close()
        elif mt == "Listen":
            log("Listen -> Attached")
            mux_reply(conn, 0 if tag == 0 else tag, {"MessageType": "Result", "Number": 0})
            mux_reply(conn, 0, device)
            time.sleep(0.6)  # ПК должен сам закончить ждать через 300 мс
            conn.close()
        elif mt == "Connect":
            port_be = req["PortNumber"]
            actual = socket.ntohs(port_be)
            assert req["DeviceID"] == 7, "неверный DeviceID"
            assert actual == device_port, f"порт {actual} != {device_port} (порядок байт?)"
            if refused < refuse_first:
                refused += 1
                log(f"Connect -> 3 (приложение «не открыто»), попытка {refused}")
                mux_reply(conn, tag, {"MessageType": "Result", "Number": 3})
                conn.close()
                continue
            log(f"Connect к порту {actual} -> OK, дальше говорю как iPad")
            mux_reply(conn, tag, {"MessageType": "Result", "Number": 0})
            with conn:
                play_ipad(conn)
            break
        else:
            log("неизвестный запрос", mt)
            conn.close()
    srv.close()


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["tcp", "usbmux", "wifi", "wifi-wrong", "wifi-plain", "wifi-pair",
                                     "wifi-pair-bad", "wifi-pair-cancel", "wifi-pair-reject"])
    ap.add_argument("--pair", metavar="IP", help="отправить привязку для Wi-Fi (только по кабелю)")
    ap.add_argument("--mdns-port", type=int, default=0, help="отвечать на поиск mDNS на 127.0.0.1:порт")
    ap.add_argument("--port", type=int, help="порт (tcp: 47800, usbmux: 27016)")
    ap.add_argument("--device-port", type=int, default=47800)
    ap.add_argument("--refuse-first", type=int, default=0, help="сколько первых Connect отклонить")
    ap.add_argument("--no-list", action="store_true", help="не поддерживать ListDevices")
    ap.add_argument("--video", type=int, default=0, metavar="СЕКУНД", help="проверить видеопоток")
    ap.add_argument("--dump", help="сохранить принятое видео в файл .h264")
    ap.add_argument("--video-size", default="1376x1032", help="область iPad в пикселях, например 2752x2064")
    ap.add_argument("--video-fps", type=int, default=30)
    ap.add_argument("--display", action="store_true", help="запросить виртуальный второй монитор")
    args = ap.parse_args()
    global VIDEO_SECONDS, VIDEO_DUMP, VIDEO_W, VIDEO_H, VIDEO_FPS, DISPLAY_TEST, PAIR_IP
    DISPLAY_TEST = args.display
    PAIR_IP = args.pair
    VIDEO_SECONDS = args.video
    VIDEO_DUMP = args.dump
    VIDEO_W, VIDEO_H = (int(v) for v in args.video_size.lower().split("x"))
    VIDEO_FPS = args.video_fps
    try:
        if args.mode == "tcp":
            serve_tcp(args.port or 47800)
        elif args.mode.startswith("wifi"):
            serve_wifi(args.port or 47800, args.mdns_port,
                       {"wifi": "ok", "wifi-wrong": "wrong", "wifi-plain": "plain"}.get(args.mode, args.mode[5:]))
        else:
            serve_usbmux(args.port or 27016, args.device_port, args.refuse_first, args.no_list)
    except Exception as e:  # noqa: BLE001
        log("ОШИБКА:", e)
        sys.exit(1)
    log("ГОТОВО")


if __name__ == "__main__":
    main()
