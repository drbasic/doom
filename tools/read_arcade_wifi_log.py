"""Read or follow the launcher log over the Arcade-Update Wi-Fi network."""
import argparse
import http.client
import sys
import time

from arcade_wifi_key import read_key
from upload_arcade_wifi import connect


def fetch(host, key, cursor):
    connection = http.client.HTTPConnection(host, timeout=5)
    try:
        connection.request("GET", f"/logs?offset={cursor}", headers={"X-Arcade-Key": key})
        response = connection.getresponse()
        payload = response.read()
        if response.status != 200:
            raise RuntimeError(f"Log request failed ({response.status}): {payload.decode(errors='replace')}")
        session = response.getheader("X-Arcade-Session", "")
        app = response.getheader("X-Arcade-App", "launcher")
        return session, app, int(response.getheader("X-Log-Start")), int(response.getheader("X-Log-Next")), payload
    finally:
        connection.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.4.1")
    parser.add_argument("--connect", action="store_true", help="Join the board's network with NetworkManager")
    parser.add_argument("--follow", action="store_true")
    args = parser.parse_args()
    try:
        key = read_key()
        if args.connect:
            connect(key)
        cursor = 0
        session = None
        disconnected = False
        while True:
            try:
                next_session, app, start, next_cursor, data = fetch(args.host, key, cursor)
            except (OSError, http.client.HTTPException):
                if not args.follow:
                    raise
                if not disconnected:
                    print("Waiting for the board to reconnect", file=sys.stderr)
                    disconnected = True
                time.sleep(1)
                continue
            if session != next_session or disconnected:
                print(f"Connected to {app}", file=sys.stderr)
                disconnected = False
                session = next_session
                if cursor:
                    cursor = 0
                    continue
            if cursor and start != cursor:
                print("Old log lines were overwritten", file=sys.stderr)
            sys.stdout.buffer.write(data)
            sys.stdout.buffer.flush()
            cursor = next_cursor
            if not data:
                if not args.follow:
                    break
                time.sleep(0.4)
    except KeyboardInterrupt:
        pass
    except (OSError, http.client.HTTPException, RuntimeError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
