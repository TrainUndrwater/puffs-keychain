---
title: The puck away from home (design, 2026-12-10)
status: Option A chosen 2026-12-10 and built with sealed requests (off until set up); not yet tested on a hotspot
---
# The puck away from home

## Goal
- The keychain joins the person's phone hotspot and still reaches the Mac bridge at home.
  - No ports opened on the home router.
  - Nothing else on the tunnel or the internet can use the bridge.
  - Off by default, behind a setting. Home Wi-Fi behaviour is unchanged.

## What already exists (checked in the code today)
- Every bridge endpoint already requires the shared secret (X-Puffs-Token, constant-time compare, 16+ chars).
  - So the "bridge auth secret" from the plan is already done; the work is making it stronger for internet use.
- The bridge only answers loopback plus the home subnet (HomeOnlyServer).
- The keychain knows one Wi-Fi network and reaches the bridge by its .local name, which only works at home.

## The catch found today
- Plain WireGuard needs one side to be reachable from the internet.
  - The keychain on a phone hotspot sits behind carrier NAT, and the Mac sits behind the home router.
  - With no port forward on the router, neither side can accept the other's first packet.
  - So plain WireGuard alone can't do this without a public relay or a router port.
- A real Tailscale client for the ESP32 now exists (MicroLink, MIT, in Espressif's registry).
  - It needs ESP-IDF 6.0. The puck is on 5.5.5 with the Waveshare BSP pinned for 5.5, so it would mean a whole-firmware toolchain upgrade.
  - Public test reports show about 70 to 90 KB of internal RAM used, crashes fixed along the way, and slow relayed transfers (about 47 KB/s over DERP, faster once direct UDP works).
  - Internal RAM on the puck is already tight (see the RAM notes in firmware/main).

## Options
- A. Tailscale Funnel on the Mac, HTTPS from the keychain (CHOSEN 2026-12-10)
  - The Mac runs Tailscale and publishes only the bridge port with Funnel, at a https://<mac>.<tailnet>.ts.net address.
    - Funnel makes an outbound connection from the Mac, so no router port is opened.
    - TLS ends on the Mac, so Tailscale's relays only see encrypted traffic.
  - The keychain uses normal HTTPS (mbedTLS and the certificate bundle already in ESP-IDF). No VPN code on the device.
  - The catch: the bridge address is reachable from the whole internet, guarded only by the bridge's own auth.
    - Hardening, all in the bridge: requests signed with HMAC plus a timestamp and nonce (no static token on the wire, replay rejected), lockout after repeated bad requests, a separate away key that can be revoked alone, and Funnel only turned on while away mode is on.
  - Cost: free. Work: small (bridge hardening, keychain HTTPS + second bridge URL, Mac setup).
- B. Native Tailscale on the keychain (closest to the original design)
  - The keychain is a real tailnet node, and a Tailscale ACL lets it reach only the Mac's bridge port.
  - Needs the ESP-IDF 6.0 upgrade first, then MicroLink. Big, risky, and it touches every milestone.
  - Revisit if the firmware moves to IDF 6 for other reasons.
- C. Plain WireGuard to a small public relay
  - A free cloud VM (for example Oracle's free tier) runs WireGuard plus Tailscale and forwards only the bridge port.
  - The keychain uses the ESPHome WireGuard component, which works on IDF 5.5.
  - Adds a server to look after, and the relay sees the bridge traffic unless it's also TLS. Not recommended.

## How Option A is built
- Two locks, one inside the other
  - Outer: https to the Mac's ts.net address. Tailscale's relays pass it through; it ends on the Mac.
  - Inner: every request is signed and every body, both ways, is sealed with AES-256-GCM. Keys come from the away key by HMAC-SHA-256.
    - No public-key step is involved, so the inner lock doesn't rest on elliptic curves or any other maths a quantum computer (or the December 2026 findings) threatens.
    - If https were broken or a certificate forged, requests and answers still couldn't be read, changed, replayed or cut short.
    - Format: firmware/main/seal.h. The keychain's C code is checked byte for byte against the Mac's Python (companion/tests/seal_host_test.c).
- Bridge (companion/puffs_away.py)
  - With "away_key" (32+ chars) in ~/.config/puffs/config.json, a second port opens on 127.0.0.1:8767 ("away_port") only.
  - Funnel forwards https://<mac>.<tailnet>.ts.net to it. The home port and its home-network rule don't change.
  - The home token is refused there. A signature works once, within 2 minutes, and never if made before the bridge last started.
  - The signature covers the method, path, time, nonce and whether a body follows. The HTTP status of an answer is sealed in too.
  - After 10 bad requests in 10 minutes it refuses bad ones quietly for 15 minutes; signed ones still pass.
  - At most 8 requests at once; a stalled one is dropped after 30 s. The Mac-only /task route is off.
- Keychain (sync.c, seal.c)
  - On the away network the home token is never sent, and the home address is never tried.
  - With the away settings incomplete (no https address, or a key under 32 chars) nothing is sent at all.
  - Nothing unsealed is ever read as an answer there.
  - https uses ESP-IDF's certificate bundle. Add config/away.cfg to the build so TLS buffers use PSRAM.
- Tests: companion/tests/test_away.py.

## Why this shape (security review, 10 Dec 2026)
- The news
  - 2 Dec 2026: the NSA, CISA and eight large companies said to speed up the move to post-quantum cryptography, after AI labs disclosed new mathematics against some public-key systems.
  - Nothing is confirmed broken. The flagged families include 256-bit elliptic curves (P-256, and by most readings X25519 and Ed25519).
  - Symmetric cryptography (AES-256, SHA-2, HMAC) isn't affected; the advice there is only "use 256-bit keys".
  - The general advice is hybrid key exchange (X25519 + ML-KEM-768). WireGuard and OpenVPN also point people to their pre-shared-key options meanwhile.
- What that means here
  - The keychain's https can only do the flagged curves. Espressif's post-quantum TLS (esp-pqc) needs ESP-IDF 6; this firmware is on 5.5.
  - Let's Encrypt certificates for ts.net names are P-256 today, and browsers stop trusting P-256 chains in March 2027, so that will change under us.
  - So https is treated as a wrapper that may fail, and the inner lock carries the security. It uses a pre-shared 256-bit key and symmetric algorithms only.
  - When the firmware moves to ESP-IDF 6, turn on hybrid TLS as well; nothing here needs to change.
- What the inner lock doesn't give
  - Forward secrecy: someone who records traffic and later gets the away key (from the Mac or the keychain's flash) can read the recordings. See "Lost keychain".
  - Hiding that requests happen, how big they are, or their path (/ask, /status): those stay visible to whoever can see inside https.

## Lost keychain
- The keychain's flash holds, unencrypted: home Wi-Fi name and password, hotspot name and password, the home token and the away key.
- What a finder can do: talk to the puck from anywhere (ask about mail, calendar, notes; save drafts and list items). It can never send mail.
- What to do: change "away_key" in config.json and restart the bridge (the away address is dead at once), change "token", and change the two Wi-Fi passwords.
- Options to shrink this, not built:
  - A one-line "lost keychain" command on the Mac that swaps both keys and restarts the bridge.
  - An away mode with fewer powers (for example no mail reading unless at home).
  - ESP32 flash encryption, so the keys can't be read out of a stolen keychain. It burns one-time fuses: it can't be undone, and a mistake can brick the board.

## Setting it up (once)
- On the Mac
  - Install Tailscale from tailscale.com or the Mac App Store and sign in.
  - Make a key: python3 -c "import secrets; print(secrets.token_urlsafe(32))". Put it in config.json as "away_key", then restart the bridge.
  - Run: tailscale funnel --bg --https=443 localhost:8767. The first time it opens a page to turn on HTTPS and Funnel for the tailnet.
  - Check it from the Mac: python3 companion/puffs_away.py check https://<mac>.<tailnet>.ts.net (signs a request, opens the sealed answer).
  - It prints the https://<mac>.<tailnet>.ts.net address. Turn it off with the same command plus "off".
- On the keychain (config/secrets.cfg)
  - CONFIG_PUFFS_WIFI2_SSID and CONFIG_PUFFS_WIFI2_PASSWORD: the phone hotspot (iPhone: Maximize Compatibility on).
  - CONFIG_PUFFS_BRIDGE_URL_AWAY: the https address above. CONFIG_PUFFS_AWAY_KEY: the same key.
  - Build with config/away.cfg added to the defaults, then flash.
- To revoke: change away_key on the Mac (the keychain stops working away until reflashed), or turn Funnel off.

## Built either way (behind settings, no UI change)
- Keychain: a second Wi-Fi network (the phone hotspot) next to home Wi-Fi, picked by whichever is in range, home first.
- Keychain: a second bridge address used when on the hotspot.
- Secrets stay in firmware/config/secrets.cfg and ~/.config/puffs/config.json only. Never in git.

## Open questions for the person
- Phone model (iPhone or Android) and hotspot name. The hotspot must offer 2.4 GHz (iPhone: turn on Maximize Compatibility).
- Is Tailscale already installed on the Mac?

## Still open
- Not yet tried on a real hotspot through Funnel (needs Tailscale on the Mac).
- The Tailscale account is now part of the picture: use two-factor sign-in on it, and keep Tailscale on 1.106.4 or later (hybrid post-quantum between Tailscale devices).
- The ts.net name shows up in public certificate logs, so expect scanners; they get 401s, unlogged once the quiet period starts.
- The keychain's clock must be within 2 minutes of the Mac's (it sets itself from the internet on joining Wi-Fi).

## Sources
- MicroLink Tailscale client: https://components.espressif.com/components/fugo101/microlink/versions/3.2.2/readme
- ESP32-S3 Tailscale field test: https://lilting.ch/en/articles/m5stack-cores3-tailscale-direct-voice-server
- ESPHome WireGuard component: https://components.espressif.com/components/esphome/wireguard
- Tailscale Funnel CLI: https://tailscale.com/docs/reference/tailscale-cli/funnel
- NSA advisory and what followed, timeline: https://www.precursorsecurity.com/blog/ai-cryptography-discoveries-post-quantum-live-updates
- Cloudflare, "Post-quantum cryptography is still safe": https://blog.cloudflare.com/pq-is-still-safe/
- Espressif post-quantum on ESP32 (needs ESP-IDF 6): https://developer.espressif.com/blog/2026/10/esp32-post-quantum-cryptography/
- Tailscale 1.106 hybrid handshakes: https://lilting.ch/en/articles/tailscale-1-106-post-quantum-hybrid-handshake


## At home

Since the 18 Dec audit the same lock is used on the home Wi-Fi, where requests travel as plain http.

- The key
  - Made from the sync token: `hex(HMAC-SHA-256(token, "puffs-home-v2 key"))`. Nothing new to set up.
  - The token itself never goes into a request the keychain sends.
- Keychain to Mac (port 8765)
  - Every request is signed and its body sealed, exactly as away. Answers come back sealed.
  - A keychain whose clock is more than two minutes off is refused; the bridge then sets its clock (`/api/time`) and the next request works.
- Mac to keychain (`/api/...`)
  - The Mac tools and the bridge send a single-use signature (`X-Puffs-Auth`) instead of the token. The body is not sealed in this direction.
- Switching the old way off
  - Until you switch, the bridge still takes the plain token on the home network and the Mac still sends it to the keychain, so an older build keeps working.
  - After the keychain is flashed with this build: set `"home_link": "sealed"` in `~/.config/puffs/config.json` and restart the bridge. From then the plain token works only from the Mac itself and is never sent to the keychain.
  - `CONFIG_PUFFS_HOME_SIGNED_ONLY=y` makes the keychain refuse the plain token too.
