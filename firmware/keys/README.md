# Firmware signing keys

This folder holds **only the public** Secure Boot key:

```
secure-boot-key.pub.pem
```

The server checks every uploaded and every downloaded firmware file against
this key. Without the file, uploads are accepted but marked
`nicht geprüft` in the admin page.

## Create the key pair (once, offline)

```bash
mkdir -p ~/bert-keys && cd ~/bert-keys

espsecure generate-signing-key --version 2 --scheme rsa3072 secure-boot-key.pem
espsecure extract-public-key --version 2 \
    --keyfile secure-boot-key.pem \
    secure-boot-key.pub.pem
chmod 600 secure-boot-key.pem
```

`--scheme rsa3072` macht die Schlüsselart fest. Ohne die Angabe entscheidet
die esptool-Version, welche Art Schlüssel entsteht. Ältere esptool-Versionen
bis 5.6 kennen nur `espsecure.py` mit Unterstrichen im Befehl.

Prüfen: `openssl pkey -in secure-boot-key.pem -noout -text | head -3` muss
`Private-Key: (3072 bit)` zeigen.

- `secure-boot-key.pem` is the private key. **Never** copy it here, to the Pi,
  to GitHub or into a build. Keep two offline copies (safe + second place).
- `secure-boot-key.pub.pem` is public. Commit it. It is needed to verify the
  signature and to build a Secure Boot bootloader.

Losing the private key means: no new firmware and no USB rescue for devices
with Secure Boot. See `SETUP-PROZESS.md`, section A.
