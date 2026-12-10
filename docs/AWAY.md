---
title: Puffs away from home (design, 2026-12-10)
status: two-network Wi-Fi built; tunnel option not yet chosen (A recommended)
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
- A. Tailscale Funnel on the Mac, HTTPS from the keychain (recommended for now)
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

## Built now either way (behind settings, no UI change)
- Keychain: a second Wi-Fi network (the phone hotspot) next to home Wi-Fi, picked by whichever is in range, home first.
- Keychain: a second bridge address used when on the hotspot.
- Secrets stay in firmware/config/secrets.cfg and ~/.config/puffs/config.json only. Never in git.

## Open questions for the person
- Phone model (iPhone or Android) and hotspot name. The hotspot must offer 2.4 GHz (iPhone: turn on Maximize Compatibility).
- Is Tailscale already installed on the Mac?

## Sources
- MicroLink Tailscale client: https://components.espressif.com/components/fugo101/microlink/versions/3.2.2/readme
- ESP32-S3 Tailscale field test: https://lilting.ch/en/articles/m5stack-cores3-tailscale-direct-voice-server
- ESPHome WireGuard component: https://components.espressif.com/components/esphome/wireguard
