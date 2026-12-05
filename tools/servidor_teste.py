#!/usr/bin/env python3
"""Servidor TCP mínimo para testar a telemetria do DMS.

Uso:  python3 servidor_teste.py [porta]     (padrão 5000)
Na Pi: ./dms --server IP_DO_PC:5000

Cada linha recebida é um JSON de evento. Conta microsonos por dispositivo
(só eventos "MICROSONO", que já são episódios distintos).
"""
import json
import socket
import sys
import threading
from collections import Counter

PORTA = int(sys.argv[1]) if len(sys.argv) > 1 else 5000
contagem = Counter()
trava = threading.Lock()


def atende(conn, addr):
    print(f"[+] conectado: {addr[0]}:{addr[1]}")
    buf = b""
    with conn:
        while True:
            dados = conn.recv(4096)
            if not dados:
                break
            buf += dados
            while b"\n" in buf:
                linha, buf = buf.split(b"\n", 1)
                try:
                    ev = json.loads(linha)
                except json.JSONDecodeError:
                    print("[!] linha inválida:", linha[:120])
                    continue
                with trava:
                    if ev.get("evento") == "MICROSONO":
                        contagem[ev.get("dispositivo", "?")] += 1
                    total = contagem[ev.get("dispositivo", "?")]
                print(f"{ev.get('timestamp')}  {ev.get('dispositivo')}  {ev.get('evento'):<14}"
                      f" dur={ev.get('duracao')}s ear={ev.get('ear')}  | microsonos: {total}")
    print(f"[-] desconectado: {addr[0]}")


def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", PORTA))
    s.listen()
    print(f"Servidor DMS ouvindo na porta {PORTA}")
    try:
        while True:
            conn, addr = s.accept()
            threading.Thread(target=atende, args=(conn, addr), daemon=True).start()
    except KeyboardInterrupt:
        print("\nTotal por dispositivo:", dict(contagem))


if __name__ == "__main__":
    main()
