#!/usr/bin/env python3
"""Mock FreakDisplay Host used only to validate the real Linux client against
a from-scratch, independent implementation of shared/Protocol.h (so this is
testing byte-layout compatibility, not just "the same C++ code talking to
itself"). Sends the 10 real H.264 access units from test_assets/sample.h264
at ~25fps, then idles answering Heartbeats so the auto-reconnect path isn't
triggered by this script exiting early.
"""
import socket, struct, sys, time, threading

MAGIC = 0x46524B44
DISCOVERY_MAGIC = 0x46524B51
PORT = 7624
DISC_PORT = 7625

HELLO, HELLO_ACK, VIDEO_FRAME, AUDIO_FRAME, SET_RES, HEARTBEAT, GOODBYE = range(1, 8)

def discovery_responder():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('0.0.0.0', DISC_PORT))
    while True:
        data, addr = s.recvfrom(64)
        if len(data) == 4:
            (magic,) = struct.unpack('<I', data)
            if magic == DISCOVERY_MAGIC:
                name = b"mock-host".ljust(64, b'\0')
                resp = struct.pack('<IH64s', DISCOVERY_MAGIC, PORT, name)
                s.sendto(resp, addr)
                print("[discovery] respondi para", addr)

def send_msg(sock, msg_type, payload: bytes):
    header = struct.pack('<IBI', MAGIC, msg_type, len(payload))
    sock.sendall(header + payload)

def recv_exact(sock, n):
    buf = b''
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("peer closed")
        buf += chunk
    return buf

def main():
    with open("sample.h264", "rb") as f:
        data = f.read()
    frames = [(0, 6729), (6729, 232), (6961, 409), (7370, 470), (7840, 607),
              (8447, 922), (9369, 568), (9937, 580), (10517, 781), (11298, 621)]

    threading.Thread(target=discovery_responder, daemon=True).start()

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('0.0.0.0', PORT))
    srv.listen(1)
    print("[mock host] aguardando conexao na porta", PORT)
    conn, addr = srv.accept()
    print("[mock host] cliente conectado:", addr)

    header = recv_exact(conn, 9)
    magic, mtype, length = struct.unpack('<IBI', header)
    assert magic == MAGIC and mtype == HELLO, f"handshake inesperado: type={mtype}"
    hello_payload = recv_exact(conn, length)
    proto_version, client_name = struct.unpack('<H64s', hello_payload)
    print(f"[mock host] Hello recebido: protocolVersion={proto_version} clientName={client_name.rstrip(chr(0).encode())}")

    ack = struct.pack('<BBIIIBIB', 1, 1, 320, 240, 25, 0, 48000, 2)
    send_msg(conn, HELLO_ACK, ack)
    print("[mock host] HelloAck enviado (320x240 @ 25fps)")

    frame_number = 0
    for (pos, size) in frames:
        chunk = data[pos:pos+size]
        key = 1 if frame_number == 0 else 0
        payload_header = struct.pack('<QQB', frame_number, int(time.time()*1e6), key)
        send_msg(conn, VIDEO_FRAME, payload_header + chunk)
        print(f"[mock host] VideoFrame #{frame_number} ({size} bytes, keyFrame={key}) enviado")
        frame_number += 1
        time.sleep(0.04)

    print("[mock host] todos os frames enviados; aguardando SetResolution/Heartbeat por 3s...")
    conn.settimeout(3.0)
    try:
        while True:
            header = recv_exact(conn, 9)
            magic, mtype, length = struct.unpack('<IBI', header)
            payload = recv_exact(conn, length) if length else b''
            if mtype == SET_RES:
                w, h, fps = struct.unpack('<III', payload)
                print(f"[mock host] SetResolution recebido: {w}x{h} @ {fps}fps")
            elif mtype == HEARTBEAT:
                ts, is_reply = struct.unpack('<QB', payload)
                print(f"[mock host] Heartbeat recebido (isReply={is_reply})")
    except (socket.timeout, ConnectionError):
        pass

    print("[mock host] encerrando")

if __name__ == "__main__":
    main()
