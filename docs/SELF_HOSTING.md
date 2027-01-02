# Self-hosting the relay server

Drishti Remote works without a server on a LAN (direct TCP + discovery). For connections across networks you run your own relay/rendezvous server. It is stateless, lightweight, and never sees decrypted session content.

## Requirements

- A host with Docker, or Linux x64 with a `DrishtiRelay` build or the self-contained `DrishtiRelay-linux-x64.tar.gz` release archive (bundles Qt/OpenSSL in `lib/`; glibc, libstdc++, libz, and base system libraries come from the host).
- An inbound TCP port for WebSockets: `47800` by default.
- Optional: an inbound UDP port on the same relay host for P2P hole punching endpoint reflection: `47800` by default (the same numeric port as the WebSocket port, or set `DRISHTI_UDP_PORT`). Without it, sessions still work through the relay; P2P is simply not attempted.
- For internet use, a DNS name and TLS certificate. Use `wss://` in the app.

Resource target: ~20–60 MB RAM idle for the relay process. There is no database.

## Linux local quick start (no Docker)

```bash
scripts/build.sh
scripts/relay.sh foreground   # Ctrl+C stops it
```

Use `scripts/relay.sh background`, `scripts/relay.sh status`, and `scripts/relay.sh stop` for a background instance. Logs and the PID file live in `~/.local/state/drishti-remote/`. Set `DRISHTI_URLS` to change the bind address or port.

The Linux app can also launch the relay itself from **Settings → Local relay server**: it resolves the bundled `relay/DrishtiRelay` (or the dev build), injects a random per-process `DRISHTI_CONTROL_TOKEN`, writes `relay.log`, `relay.err.log`, and `relay.pid` under `~/.local/state/drishti-remote/`, and controls it through the loopback-only `/internal/control` endpoint (Start, Pause, Resume, Stop; it stops the relay when the app exits). For a standalone relay, save its URL under **Settings** and choose **Device ID through relay** in **Connect**. The host must register with the same relay. Other machines need the relay machine's reachable address; `127.0.0.1` is local to each machine.

## Option A: Docker Compose (recommended for servers)

From the repository root:

```bash
docker compose up -d --build
docker compose logs -f
```

This builds `drishti-relay:0.1.0`, publishes TCP port `47800` and UDP port `47800` (for optional P2P reflection), and restarts the container unless stopped.

Test it:

```bash
curl http://127.0.0.1:47800/healthz
```

Point the app's **Relay URL** at `ws://<server-ip>:47800` for a plain HTTP test.

To update:

```bash
git pull
docker compose build --pull
docker compose up -d
```

## Option B: release binary

Download `DrishtiRelay-linux-x64.tar.gz` from the [releases page](https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases) and extract it:

```bash
tar -xzf DrishtiRelay-linux-x64.tar.gz
sudo mkdir -p /opt/drishti-relay
sudo cp -a DrishtiRelay-linux-x64/. /opt/drishti-relay/
sudo cp /opt/drishti-relay/systemd/drishti-relay.service /etc/systemd/system/
```

Run `/opt/drishti-relay/DrishtiRelay` directly, or as `/opt/drishti-relay/relay/DrishtiRelay` inside the extracted `DrishtiRemote-linux-x64.tar.gz` app bundle. Keep the `lib/` directory next to the binary; the archive bundles its Qt and OpenSSL runtime libraries, while base system libraries are provided by the host.

Configuration (environment variables):

- `DRISHTI_URLS` (or `QT_...`/`DRISHTI_LISTEN`) controls the listen address. Default: `0.0.0.0:47800`.
- `DRISHTI_UDP_PORT` overrides the UDP reflection port used for P2P hole punching. Default: the port from the listen address (fallback `47800`). Set an invalid/zero value or leave the port unusable to disable reflection and run relay-only.
- `DRISHTI_CONTROL_TOKEN` enables the loopback-only `POST /internal/control` lifecycle endpoint (`pause`, `resume`, `shutdown`) authenticated by the `X-Drishti-Control-Token` header. Leave it unset for normal standalone/Docker deployments.
- The app's Relay URL is separate: set it in Drishti Remote → Settings → Relay URL.

Shipped systemd unit (`/etc/systemd/system/drishti-relay.service`; the release archive copies it under `systemd/` and the repository copy lives in `deploy/systemd/`):

```ini
[Unit]
Description=Drishti Relay Server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=drishti
Group=drishti
WorkingDirectory=/opt/drishti-relay
Environment=DRISHTI_URLS=0.0.0.0:47800
ExecStart=/opt/drishti-relay/DrishtiRelay
Restart=always
RestartSec=5
LimitNOFILE=65536
NoNewPrivileges=true
PrivateTmp=true

[Install]
WantedBy=multi-user.target
```

Then `systemctl enable --now drishti-relay`. Bind to `127.0.0.1` instead when a reverse proxy terminates TLS. The relay needs no writable data directory; keep it read-only where possible.

## TLS with a reverse proxy

Use a reverse proxy for HTTPS/WSS. For Caddy, use:

```caddyfile
relay.example.com {
    reverse_proxy 127.0.0.1:47800
}
```

Caddy obtains certificates automatically and proxies WebSockets. Nginx needs explicit upgrade headers:

```nginx
server {
    listen 443 ssl;
    server_name relay.example.com;

    # ssl_certificate / ssl_certificate_key ...

    location / {
        proxy_pass http://127.0.0.1:47800;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_set_header Host $host;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_read_timeout 3600s;
    }
}
```

Set the app's Relay URL to `wss://relay.example.com`.

P2P hole punching uses UDP reflection directly on the relay host, not through the HTTP reverse proxy. Keep the relay's UDP port reachable (for example allow UDP `47800` in the firewall). If only TCP through the proxy is reachable, P2P negotiation fails safely and every session uses the relayed WebSocket path.

## Firewall and network

- Allow inbound TCP `47800` (or `443` when using a TLS proxy) on the relay host.
- Optional P2P: allow inbound UDP `47800` (or `DRISHTI_UDP_PORT`) on the relay host. The reflection endpoint is a tiny stateless nonce echo used only for NAT endpoint discovery.
- The relay does not call out at runtime.
- Hosts and controllers need outbound access to the relay URL. They do **not** need inbound ports when using the relay; for P2P hole punching they also send/receive UDP to the relay's UDP port and to each other's discovered endpoints (outbound-initiated, with relay fallback).
- Clients that must reach the relay through an HTTP proxy can set **Settings → Hosting & network → HTTP proxy (optional)** to an `http://` or `https://` proxy URL (HTTP CONNECT, no credentials or paths). Both host registration and controller relay connections use it; direct TCP, LAN discovery, P2P UDP, and the local relay bypass it.
- For direct connections instead, allow inbound TCP on the host's direct port (default `47821`) and share `host:port` or `[ipv6]:port`. The host listens on IPv4 and IPv6 when bound to all interfaces, and controllers fall back across resolved IPv4/IPv6 addresses with a 250 ms happy-eyeballs stagger. In **Settings → Hosting & network** you can turn the direct listener, relay registration, LAN discovery (UDP `47825`), and P2P on or off independently, and change the direct port (1024–65535).

## Endpoints

| Endpoint | Purpose |
|---|---|
| `GET /` | Static landing page with brand mark and stamped server version |
| `GET /favicon.svg` | Vector brand icon |
| `GET /favicon.ico` | Multi-size ICO brand icon |
| `GET /healthz` | JSON status with paused flag, online hosts, active session counts, and `udpPort` (null when P2P reflection is off) |
| `GET /api/info` | Server name, version, protocol version, counts, and `udpPort` |
| `WS /ws/host` | Host registration and session frames |
| `WS /ws/control` | Controller connect requests and session frames |
| `UDP 47800` | Stateless UDP endpoint reflection for P2P hole punching (when enabled; `DRR1` nonce request → `DRA1` observed IPv4/port response) |
| `POST /internal/control` | Loopback-only pause/resume/shutdown when `DRISHTI_CONTROL_TOKEN` is set (used by the app-local launcher) |

## Scaling and limits

A single process handles many hosts and sessions; it keeps only WebSocket state. Current server limits:

- 8 active sessions per host.
- 30 pending controller connects per minute per host.
- 16 MiB maximum WebSocket message; 2 MiB maximum base64 text relay payload.
- 20-second WebSocket keep-alive.

For large deployments, run multiple relay instances behind a load balancer with sticky sessions, or run per-region relays and configure different Relay URLs per client. There is no shared state between instances yet.

## Troubleshooting

- **App shows "Relay error"** — confirm `curl /healthz` works on the server, the URL uses `ws://` or `wss://`, and no proxy strips the `Upgrade` header.
- **"That device ID is already online"** — the host is registered twice (two app instances or a stale connection). Stop the duplicate or generate a new device ID in Settings.
- **`connect_failed: offline`** — the host is not connected to the same relay or its relay URL differs.
- **`relay_paused`** — the relay is paused (likely via **Settings → Local relay server**); choose **Resume** or wait for the host to unpause it.
- **`host_busy`** — the host already has 8 sessions.
- **`rate_limited`** — too many connect attempts in a minute; wait and retry.
- **TLS issues** — browsers/apps reject self-signed certificates. Use a trusted certificate or a private CA installed on both machines.
- **Port 47800 already in use** — another relay is running (standalone, Docker, or `scripts/relay.sh`). Stop the other one, or change **Relay URL** to another port such as `ws://127.0.0.1:49000` on **all** devices.

## Security notes

- The relay is intentionally outside the trust boundary for session content. SRP-6a and AES-256-GCM run end-to-end between host and controller.
- Still treat the relay host as security-sensitive: keep it patched, restrict SSH/admin access, and do not log request bodies.
- The server does not require accounts or store session data. Anyone who knows a host's 9-digit ID can attempt a connection, but must pass SRP and (for attended sessions) obtain approval on the host.
- Prefer `wss://` on untrusted networks so metadata and connection contents are protected in transit as well.
