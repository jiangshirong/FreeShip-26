"""Collect successful FreeShip updates and display aggregate counts."""

import argparse
import json
import re
import sqlite3
from contextlib import closing
from http.server import BaseHTTPRequestHandler, HTTPServer


ENDPOINT = "/freeship/metrics/update"
PORT = 17643
DATABASE = "/var/lib/freeship26-update-counts/updates.sqlite3"
PLATFORMS = {"windows", "linux-deb", "linux-flatpak"}
PHASES = {"downloaded", "activated"}
VERSION = re.compile(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}")
RECEIPT = re.compile(r"[a-f0-9]{64}")


def initialize(database):
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("""
            CREATE TABLE IF NOT EXISTS completed_updates (
                platform TEXT NOT NULL,
                version TEXT NOT NULL,
                receipt TEXT NOT NULL,
                phase TEXT NOT NULL,
                PRIMARY KEY (platform, version, receipt, phase)
            ) WITHOUT ROWID
        """)


def valid_receipt(value):
    return (isinstance(value, dict) and value.keys() == {"platform", "version", "receipt", "phase"}
            and all(isinstance(field, str) for field in value.values())
            and value["platform"] in PLATFORMS
            and value["phase"] in PHASES
            and VERSION.fullmatch(value["version"])
            and RECEIPT.fullmatch(value["receipt"]))


def summary(database):
    with closing(sqlite3.connect(database)) as db:
        db.execute("BEGIN")
        rows = db.execute("""
            SELECT version, platform, phase, COUNT(*) FROM completed_updates
            GROUP BY version, platform, phase
        """).fetchall()
        awaiting = db.execute("""
            SELECT d.version, d.platform, COUNT(*) FROM completed_updates AS d
            WHERE d.phase = 'downloaded' AND NOT EXISTS (
                SELECT 1 FROM completed_updates AS a WHERE a.platform = d.platform
                    AND a.version = d.version AND a.receipt = d.receipt AND a.phase = 'activated'
            )
            GROUP BY d.version, d.platform
        """).fetchall()
    by_version = {}
    for version, platform, phase, count in sorted(rows, key=lambda r: (tuple(map(int, r[0].split("."))), r[1])):
        item = by_version.setdefault(version, {"version": version, "downloaded": 0, "activated": 0,
                                               "awaiting_activation": 0, "platforms": {}})
        detail = item["platforms"].setdefault(platform, {"downloaded": 0, "activated": 0, "awaiting_activation": 0})
        item[phase] += count
        detail[phase] = count
    for version, platform, count in awaiting:
        item = by_version[version]
        item["awaiting_activation"] += count
        item["platforms"][platform]["awaiting_activation"] = count
    return list(by_version.values())


class ReceiptHandler(BaseHTTPRequestHandler):
    timeout = 4

    def log_message(self, *_):
        pass

    def respond(self, status):
        self.send_response(status)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_POST(self):
        length = self.headers.get("Content-Length", "")
        if not re.fullmatch(r"[0-9]{1,3}", length) or not 0 < int(length) <= 512:
            self.respond(413)
            return
        try:
            body = self.rfile.read(int(length))
        except TimeoutError:
            self.respond(400)
            return
        # Finish reading the bounded request before closing a rejected connection.
        # Closing with unread data can reset the TCP connection before the reply arrives.
        if self.path != ENDPOINT:
            self.respond(404)
            return
        if self.headers.get_content_type() != "application/json":
            self.respond(415)
            return
        try:
            value = json.loads(body)
        except ValueError:
            self.respond(400)
            return
        if not valid_receipt(value):
            self.respond(400)
            return
        try:
            with closing(sqlite3.connect(self.server.database)) as db, db:
                db.execute("INSERT OR IGNORE INTO completed_updates VALUES (?, ?, ?, ?)",
                           (value["platform"], value["version"], value["receipt"], value["phase"]))
        except sqlite3.Error:
            self.respond(503)
            return
        self.respond(204)


def create_server(database, port=PORT):
    initialize(database)
    server = HTTPServer(("127.0.0.1", port), ReceiptHandler)
    server.database = database
    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("serve", "summary"))
    parser.add_argument("--database", default=DATABASE)
    args = parser.parse_args()
    if args.action == "summary":
        print(json.dumps(summary(args.database), indent=2))
    else:
        with create_server(args.database) as server:
            server.serve_forever()


if __name__ == "__main__":
    main()
