"""Install the update counter on the dedicated FreeShip nginx host as root."""

import os
import subprocess
import time
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

from update_counts import ENDPOINT, PORT


PROGRAM = Path("/opt/freeship26/update_counts.py")
UNIT = Path("/etc/systemd/system/freeship26-update-counts.service")
SITE = Path("/etc/nginx/sites-available/freeship26-updates")
ANCHOR = "    include /etc/nginx/snippets/freeship26-updates.conf;\n"
INCLUDE = "    include /etc/nginx/freeship26-update-counts.conf;\n"
PROXY = Path("/etc/nginx/freeship26-update-counts.conf")
PROXY_CONFIG = f"""location = {ENDPOINT} {{
    access_log off;
    client_max_body_size 512;
    client_body_timeout 5s;
    proxy_connect_timeout 2s;
    proxy_read_timeout 7s;
    proxy_pass http://127.0.0.1:{PORT};
}}
"""
UNIT_CONFIG = f"""[Unit]
Description=FreeShip 26 update counts
After=network.target

[Service]
Type=simple
ExecStart=/usr/bin/python3 -B {PROGRAM} serve
DynamicUser=yes
StateDirectory=freeship26-update-counts
UMask=0077
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
Restart=on-failure

[Install]
WantedBy=multi-user.target
"""


def run(*command):
    subprocess.run(command, check=True)


def verify_local_service():
    request = Request(f"http://127.0.0.1:{PORT}{ENDPOINT}", data=b"{}", headers={"Content-Type": "application/json"})
    for _ in range(15):
        try:
            with urlopen(request, timeout=1):
                raise RuntimeError("The update counter accepted an invalid receipt")
        except HTTPError as error:
            if error.code == 400:
                return
            raise
        except URLError:
            time.sleep(.2)
    raise RuntimeError("The update count service did not start")


def main():
    if os.geteuid() != 0:
        raise SystemExit("Root access to the FreeShip update host is required")
    before = SITE.read_text()
    if before.count(ANCHOR) != 1 or before.count(INCLUDE) > 1:
        raise SystemExit("The FreeShip HTTPS configuration does not match the expected site")
    program = Path(__file__).with_name("update_counts.py").read_bytes()
    files = {PROGRAM: program, UNIT: UNIT_CONFIG.encode(), PROXY: PROXY_CONFIG.encode()}
    replacing = []
    for path, data in files.items():
        if path.is_symlink() or (path.exists() and path.read_bytes() != data):
            raise SystemExit(f"Review existing configuration before replacing {path}")
        if not path.exists():
            replacing.append(path)
    was_active = subprocess.run(["systemctl", "is-active", "--quiet", UNIT.name]).returncode == 0
    was_enabled = subprocess.run(["systemctl", "is-enabled", "--quiet", UNIT.name]).returncode == 0
    try:
        for path in replacing:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(files[path])
        if INCLUDE not in before:
            SITE.write_text(before.replace(ANCHOR, ANCHOR+INCLUDE))
        run("nginx", "-t")
        run("systemctl", "daemon-reload")
        run("systemctl", "enable", "--now", UNIT.name)
        verify_local_service()
        run("systemctl", "reload", "nginx")
    except Exception:
        if not was_active:
            subprocess.run(["systemctl", "stop", UNIT.name], check=False)
        if not was_enabled:
            subprocess.run(["systemctl", "disable", UNIT.name], check=False)
        if INCLUDE not in before:
            SITE.write_text(before)
        for path in replacing:
            path.unlink(missing_ok=True)
        run("systemctl", "daemon-reload")
        run("nginx", "-t")
        run("systemctl", "reload", "nginx")
        raise


if __name__ == "__main__":
    main()
