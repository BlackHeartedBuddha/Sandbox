# control_server.py
import socket

HOST = '0.0.0.0'  # Listen on all interfaces
PORT = 9999       # Must match Unity's client port

with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
    s.bind((HOST, PORT))
    s.listen()
    print(f"🚀 Waiting for Unity client on port {PORT}...")
    conn, addr = s.accept()
    with conn:
        print(f"✅ Connected by {addr}")
        while True:
            command = input("Enter control command (e.g. FORWARD, LEFT): ").strip()
            if not command:
                continue
            conn.sendall(command.encode('utf-8'))
