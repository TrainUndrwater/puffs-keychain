---
title: Puffs away from home (design, 2026-12-10)
status: Option A chosen 2026-12-10 and built (off until set up); not yet tested on a hotspot
---
# Puffs away from home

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
  - It needs ESP-IDF 6.0. Puffs is on 5.5.5 with the Waveshare BSP pinned for 5.5, so it would mean a whole-firmware toolchain upgrade.
  - Public test reports show about 70 to 90 KB of internal RAM used, crashes fixed along the way, and slow relayed transfers (about 47 KB/s over DERP, faster once direct UDP works).
  - Internal RAM on Puffs is already tight (see the RAM notes in firmware/main).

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
- Bridge (companion/puffs_away.py)
  - With "away_key" (32+ chars) in ~/.config/puffs/config.json, a second port opens on 127.0.0.1:8767 ("away_port"; 8766 is the Kokoro voice) only.
  - Funnel forwards https://<mac>.<tailnet>.ts.net to it. The home port and its home-network rule don't change.
  - The away port takes only signed requests (header X-Puffs-Auth: v1 time nonce HMAC-SHA256 of method, path, time, nonce).
    - The home token is refused there. Time must be within 2 minutes, and each nonce works once.
    - After 10 bad requests in 10 minutes it refuses bad ones quietly for 15 minutes; signed ones still pass. The Mac-only /task route is off.
- Keychain (sync.c)
  - On the away network with CONFIG_PUFFS_BRIDGE_URL_AWAY and CONFIG_PUFFS_AWAY_KEY set, every bridge request is signed and the home token is never sent.
  - https uses ESP-IDF's certificate bundle. Add config/away.cfg to the build so TLS buffers use PSRAM.
- Tests: companion/tests/test_away.py.

## Setting it up (once)
- On the Mac
  - Install Tailscale from tailscale.com or the Mac App Store and sign in.
  - Make a key: python3 -c "import secrets; print(secrets.token_urlsafe(32))". Put it in config.json as "away_key", then restart the bridge.
  - Run: tailscale funnel --bg --https=443 localhost:8767. The first time it opens a page to turn on HTTPS and Funnel for the tailnet.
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

## Left for the security review
- The ts.net name shows up in public certificate logs, so expect scanners; they get 401s and go unlogged once the quiet period starts.
- The away key sits in the keychain's flash unencrypted; a stolen keychain means changing away_key.
- Request bodies aren't signed; TLS protects them in transit.

## Sources
- MicroLink Tailscale client: https://components.espressif.com/components/fugo101/microlink/versions/3.2.2/readme
- ESP32-S3 Tailscale field test: https://lilting.ch/en/articles/m5stack-cores3-tailscale-direct-voice-server
- ESPHome WireGuard component: https://components.espressif.com/components/esphome/wireguard
- Tailscale Funnel CLI: https://tailscale.com/docs/reference/tailscale-cli/funnel
