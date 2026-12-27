# Self-hosting the relay server

Drishti Remote works without a server on a LAN (direct TCP + discovery). For connections across networks you run your own relay/rendezvous server. It is stateless, lightweight, and never sees decrypted session content.

## Requirements

- A Linux or Windows host with Docker, or the published `DrishtiRelay` binary (no runtime to install — the release archive is self-contained).
- An inbound TCP port for WebSockets: `47800` by default.
- Optional: an inbound UDP port on the same relay host for P2P hole punching endpoint reflection: `47800` by default (the same numeric port as the WebSocket port, or set `DRISHTI_UDP_PORT`). Without it, sessions still work through the relay; P2P is simply not attempted.
- For internet use, a DNS name and TLS certificate. Use `wss://` in the app.

Resource target: ~20–60 MB RAM idle for the relay process. There is no database.

## Quick decision guide

- **The in-app relay buttons** in Drishti Remote **Settings → Local relay server** use the bundled `relay/DrishtiRelay` binary from the release tarball. No separate runtime is needed. When the card says **Relay server ready**, click **Start**, then **Pause/Resume**, **Stop**, or **Close** as needed.
- **If the card says the relay files are missing:** re-extract the full app tarball (keep the `relay/` folder next to `DrishtiRemote`), or use a standalone relay (below), then click **Refresh**.
- Full novice walkthrough and troubleshooting: see the **Relay server: beginner's step-by-step** section in the [README](../README.md#relay-server-beginners-step-by-step).

## Linux local quick start (no Docker)

From the repository root:

```bash
# Foreground; Ctrl+C stops it. Builds the server first if needed.
scripts/relay.sh

# Or background mode: start, check, stop
scripts/relay.sh -b
scripts/relay.sh -s
scripts/relay.sh -x
```

- The server listens on `0.0.0.0:47800`; `-p 49000` changes the port and `-B` forces a rebuild.
- Logs and the background PID file live in `~/.local/state/drishti-remote/` (`relay.log`, `relay.err.log`, `relay.pid`).
- App: default **Relay URL** is `ws://127.0.0.1:47800`; turn on **Enable relay** in Settings.
- Another machine on the same Wi-Fi: set its **Relay URL** to `ws://<this-PC-IP>:47800`, allow inbound TCP `47800` in the firewall (and UDP `47800` if you want P2P hole punching), and connect with the PC's 9-digit device ID.

## In-app local relay controls (Linux app)

The app can manage a local relay process from **Settings → Local relay server** without Docker or a separate terminal. It uses the bundled self-contained `relay/DrishtiRelay` binary; development builds find `build/server/DrishtiRelay`. When the binary is missing the buttons are disabled and the card explains what is needed.

- **Start** launches the server on `0.0.0.0` and the port from **Relay URL** (for example `ws://127.0.0.1:47800`), using a random per-launch token for the loopback control endpoint. Only plain `ws://` root URLs on a valid port can be started locally; use a TLS reverse proxy for `wss://` in production. The server also binds UDP on the same numeric port for P2P reflection; if that UDP port is unavailable the relay still runs in relay-only mode.
- **Pause / Resume** refuses new host registrations (`register_failed` with `relay_paused`) and controller connect requests (`connect_failed` with `relay_paused`), while existing paired sessions keep relaying.
- **Stop** asks the server to shut down gracefully over the authenticated loopback endpoint. **Close** kills the relay process immediately and disconnects active sessions.
- The relay process is also stopped when the app exits. Its stdout/stderr is captured for failure details and lifecycle actions are written to the app log (no tokens or session content).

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

Download `DrishtiRelay-linux-x64.tar.gz` from the [releases page](https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases), extract it, and run `./DrishtiRelay` (or `./relay/DrishtiRelay` inside the app tarball). The archive is self-contained; no Qt installation is required.

Configuration (environment variables):

- `DRISHTI_URLS` (or `QT_...`/`DRISHTI_LISTEN`) controls the listen address. Default: `0.0.0.0:47800`.
- `DRISHTI_UDP_PORT` overrides the UDP reflection port used for P2P hole punching. Default: the port from the listen address (fallback `47800`). Set an invalid/zero value or leave the port unusable to disable reflection and run relay-only.
- `DRISHTI_CONTROL_TOKEN` enables the loopback-only `POST /internal/control` lifecycle endpoint (`pause`, `resume`, `shutdown`) authenticated by the `X-Drishti-Control-Token` header. Leave it unset for normal standalone/Docker deployments.
- The app's Relay URL is separate: set it in Drishti Remote → Settings → Relay URL.

Example systemd unit (`/etc/systemd/system/drishti-relay.service`; a copy lives in `deploy/systemd/`):

```ini
[Unit]
Description=Drishti Remote relay server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=drishti
WorkingDirectory=/opt/drishti-relay
Environment=DRISHTI_URLS=0.0.0.0:47800
ExecStart=/opt/drishti-relay/DrishtiRelay
Restart=always
RestartSec=3
NoNewPrivileges=true
PrivateTmp=true

[Install]
WantedBy=multi-user.target
```

Then `systemctl enable --now drishti-relay`. Bind to `127.0.0.1` instead when a reverse proxy terminates TLS. The relay needs no writable data directory; keep it read-only where possible.

## TLS with a reverse proxy

Use a reverse proxy for HTTPS/WSS. Caddy is the simplest option; an example is in [`deploy/Caddyfile.example`](../deploy/Caddyfile.example):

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
- For direct connections instead, allow inbound TCP on the host's direct port (default `47821`) and share `host:port`.

## Endpoints

| Endpoint | Purpose |
|---|---|
| `GET /` | Static landing page with brand mark |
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
- **Port 47800 already in use** — another relay is running (in-app, standalone, Docker, or `scripts/relay.sh`). Stop the other one, or change **Relay URL** to another port such as `ws://127.0.0.1:49000` on **all** devices.

## Security notes

- The relay is intentionally outside the trust boundary for session content. SRP-6a and AES-256-GCM run end-to-end between host and controller.
- Still treat the relay host as security-sensitive: keep it patched, restrict SSH/admin access, and do not log request bodies.
- The server does not require accounts or store session data. Anyone who knows a host's 9-digit ID can attempt a connection, but must pass SRP and (for attended sessions) obtain approval on the host.
- Prefer `wss://` on untrusted networks so metadata and connection contents are protected in transit as well.
