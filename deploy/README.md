# Running Bert with Docker

Everything runs in five containers that are started and kept alive by Docker:

| Container | Task |
|---|---|
| `db` | MariaDB. No port to the outside, only the other containers can reach it. |
| `api` | The API for the displays and the admin page. Applies the database migrations on start. |
| `worker` | Runs the scraper and then the renderer in a loop. |
| `web` | nginx: HTTPS, the admin page (`index.html`, `style.css`, `app.js`), forwards `/api/` to the API. The only container with open ports (80, 443, 8443). |
| `backup` | Dumps the database every night at 03:00 into `backups/`, keeps the last 14. |

## Requirements

- A Raspberry Pi 4 or 5 (64-bit OS) or any Linux machine, with internet access.
- A fixed IP address (static or DHCP reservation). The server certificate and every display know it.
- Recommended: a USB SSD instead of the SD card (the database writes a lot).

## Install

```bash
git clone <repository> bert && cd bert
chmod +x install.sh epaper          # needed if the files were downloaded
./install.sh
```

The script asks for the school number, the VpMobil24 login, the IP address and the time zone. The
database and admin passwords are created automatically, a local certificate is created and
everything is started. The admin password is shown once at the end.

Afterwards open `https://<ip>:8443/admin/`. The browser warns until it trusts the local CA: copy
`certs/public/ca.crt` from the server (scp or USB) and import it as a trusted authority. The CA is
not offered over plain HTTP.

## Adding a display

The display does not need a laptop or a cable. Everything travels in a QR code on a label.

1. **WLAN einmal eintragen.** Admin page → „Einrichtung“ → WLAN 1 (name and password).
   WLAN 2 is optional, so a display keeps working when the school changes its WLAN.
2. **Etikett drucken.** „Geräte“ → „Gerät anlegen“ → room → the label appears. Print it.
   The QR code carries the WLAN, the server address, the CA fingerprint and the code from the
   label (valid until the admin confirms).
3. **Strom an.** A display without settings opens its own WLAN `bert-setup` for 10 minutes.
   The first time this network is open. Later the setup code from the label protects it.
   The open network only hands over the data; without the code from the label a device
   cannot be added. It ends after 10 minutes and never opens by itself again.
4. **QR scannen.** Connect the phone to `bert-setup`, then scan the label with the normal camera
   app. The page of the display opens and takes over WLAN, server and code. Check it, save.
   The display restarts, joins the school WLAN and downloads the CA (checked against the
   fingerprint from the label).
5. **Bestätigen.** The display sends its code and appears under „Wartet auf
   Bestätigung“ with a pair code. Compare it with the label and confirm. The display then gets
   its first image within a few minutes; until then it checks in every two minutes.

Three short presses on BOOT open the setup WLAN at any time. After six wake-ups in a row that
fail, it opens by itself for 15 minutes. A wrong WLAN, a new router or a wrong server address
therefore never locks a display out.

### Without the QR code

The serial console still works. Reset the display and type within 10 seconds (`help` shows all
commands). One value per line:

```
set ssid <WiFi name>
set pass <WiFi password>
set ssid2 <second WiFi, optional>
set pass2 <password of the second WiFi>
set server https://<ip>
set server2 <second server address, optional>
set ca <content of certs/public/ca.b64>
set enrollcode <code from the label>
start
```

`set enrollcode` starts the same enrollment as the QR code: the display gets its id and token
from the server and waits for the confirmation in the admin page. `set id` and `set token`
still exist for displays from before the onboarding.

## Daily use

| Command | Meaning |
|---|---|
| `./epaper status` | containers, server answer, latest backup, disk space |
| `./epaper logs [api\|worker\|web\|db\|backup]` | follow the logs |
| `./epaper update` | backup, `git pull`, rebuild, restart (database migrations run automatically) |
| `./epaper backup` / `restore FILE` | database backup now / restore it |
| `./epaper backup-sync` | copy all backups to the USB stick now |
| `./epaper backup-target DIR` | use a USB stick as the second backup location |
| `./epaper rescue-export` / `rescue-import FILE` | encrypted copy of the secrets and the CA / restore them |
| `./epaper devices list` | displays, firmware, last contact |
| `./epaper firmware-add FILE BOARD VERSION` | make a firmware file available, then `./epaper devices fw all VERSION` |
| `./epaper teachers-import FILE.csv` | teacher names (`abbreviation;name`) |
| `./epaper admin-password` | new admin password |
| `./epaper certs --ip ADDRESS` | new server certificate (after an IP change) |

After a power failure everything starts again by itself (`restart: unless-stopped`).

## Certificates

`install.sh` creates a local CA and a server certificate (`certs/`):

- `certs/ca/ca.key` is the private key of the CA. It is not mounted into any container. **Keep a copy
  somewhere else.** Without it no new server certificate can be created.
- `certs/public/ca.crt` goes into the browsers, `certs/public/ca.b64` (one line) into the displays.
- The displays only trust this CA. If the IP address changes, run `./epaper certs --ip NEW-ADDRESS`:
  the CA stays the same, so the displays keep working.
- The certificates are valid from 2020 to 2060 on purpose: a display has no reliable clock and would
  reject a certificate that starts "today". Only Bert trusts this CA.

## Backups

Every night at 03:00 the `backup` container writes `backups/epaper-YYYY-MM-DD_HHMM.sql.gz`
and keeps the last 14 days. `./epaper backup` does the same by hand. Each dump is checked with
`gzip -t` and must not be almost empty, so a broken dump fails loudly instead of silently.

### Second copy on a USB stick

The SD card and the Pi can fail together. A second copy on a USB stick is cheap and safe.

- During `./install.sh`: answer the question "Folder on the USB stick".
- Later, without a new installation: `./epaper backup-target /media/USER/STICK/bert`.

The folder gets the marker file `.bert-backup-target`. Without that marker `./epaper backup-sync`
refuses to copy, because an empty mount point would quietly fill the SD card instead.
`install.sh` can also install a systemd timer that copies the backups every night at 03:30
(`systemctl list-timers bert-backup-sync.timer`). By hand: `./epaper backup-sync`.
Old copies on the stick are deleted after 21 days.

### Secrets and the CA

`./epaper rescue-export` writes `backups/bert-rescue-<date>.tar.gz.enc` with `.env`, `.env.db`,
`certs/` (including the CA key) and `firmware/keys/`. You choose a passphrase. The file is
encrypted with AES-256 and read back once, so a broken file is found now and not in an emergency.
Keep it away from the Pi: whoever has the passphrase has the server.

The CA key is the one thing that cannot be rebuilt. Without it, every display needs a new setup.

## Disaster: new Pi

1. Install the same Bert version on the new Pi: `git clone <repo> bert && cd bert && ./install.sh`.
   Do **not** use `sudo`: the files must belong to your user, otherwise the nightly copy cannot
   read `.env`. The script asks for sudo itself where it needs it.
   Use the same IP address if possible (a DHCP reservation keeps it).
2. `./epaper rescue-import /path/bert-rescue-<date>.tar.gz.enc` copies `certs/` into place.
   It does not overwrite `.env`: the new installation has its own database password.
3. `./epaper certs --ip <new IP>` creates a new server certificate from the **old** CA, so the
   displays keep trusting the server. Do not add `--new-ca`.
4. `./epaper restore /path/epaper-<date>.sql.gz` brings back devices, rooms, schedule and teacher
   names. The command saves the current database first. The **admin password is not in the dump**:
   it lives in `.env`. The new installation has a new password, printed at the end of `install.sh`.
   Write it down, or set one with `./epaper admin-password`.
5. Check `./epaper status` and the admin page. The worker draws all displays at its next run
   (up to 5 minutes).

Not in the database: the rendered images and the firmware files. The worker draws the images
again. Put the `.bin` files back with `./epaper firmware-add FILE BOARD VERSION`, or upload
them in the admin page, before you assign an update.

If the old CA is lost, `./epaper certs --new-ca` is the only way. Then set up every display
again (`set ca ...` on the serial console or the setup page).

## Firmware signing

The admin page shows the signature state of every firmware file. Put the **public** Secure Boot key
here (never the private key):

```bash
mkdir -p firmware/keys
cp secure-boot-key.pub.pem firmware/keys/
docker compose up -d api worker
```

Without this file, uploads are accepted but marked `nicht geprüft`. With it, the server rejects any
file without a valid Secure Boot v2 signature, on upload and on download. Sign the file offline with
`tools/sign_firmware.py` (see `SETUP-PROZESS.md`, section C.2).

## Security notes

- Only ports 80 (redirect), 443 (displays) and 8443 (admin) are open. The database and the API are
  not reachable from the network. `/api/health` answers only inside the Docker network; the installer
  checks the admin endpoint instead.
- Port 443 serves only `/api/` and `/pki/`. The admin page and `/api/admin/` answer only on 8443.
  The firewall must allow 8443 only from the admin network or the tunnel.
- `.env` and `.env.db` contain secrets (mode 600). Do not commit them (see `gitignore-additions.txt`).
- The admin API asks for the login itself, nginx adds HTTPS, a Content-Security-Policy and request
  limits. Optionally restrict `/admin/` to the admin PC in `web/nginx.conf`.
- The admin page is three static files: `web/admin/index.html`, `style.css`, `app.js`.
- Admin actions, logins, setup reports and firmware changes go to the event log (30 days), shown
  under "Protokoll" in the admin page.
- Keep the OS updated (`unattended-upgrades` on Debian/Raspberry Pi OS).

## Troubleshooting

- **The server does not answer:** `./epaper status`, then `./epaper logs api`.
- **502 Bad Gateway:** the API container is not (yet) healthy: `./epaper logs api`.
- **A display cannot connect:** is the server address in `set server` the IP of the certificate? Was `set ca`
  entered? Is the display in the same WiFi? The serial monitor shows the reason.
- **Admin login blocked (429):** too many wrong passwords from one address, wait 10 minutes.